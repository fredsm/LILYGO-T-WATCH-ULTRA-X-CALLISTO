#include "../../src/track_logger.h"
#include "../../src/gps_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/crash_history.h"
#include "../../src/map_scope.h"
#include "../../src/map_gpx.h"
#include "../../src/track_file.h"
#include <SD.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();} } while(0)
namespace {
uint32_t clock_ms=100;
GpsSnapshot fix;
bool owner=false, reject=false,readable=true,stat_failure=false;
struct Pending { void* data=nullptr;size_t size=0;StorageJobFn work=nullptr;StorageCompletionFn complete=nullptr; } job;
constexpr char journal[]="/maps/mapsdata/Tracks/.recording.trk";
void tick(unsigned elapsed=100,bool location=true,double latitude_delta=0.00004){
    clock_ms+=elapsed;
    fix.valid=location;fix.fix_ms=clock_ms;fix.lat+=latitude_delta;
    track_logger_tick();
}
void finish_job(bool partial=false,bool ambiguous=false){
    CHECK(job.data);auto j=job;job={};
    bool ok=j.work(maps::track_data_root,j.data,j.size);
    std::free(j.data);
    if(partial){
        CHECK(ok);
        auto& bytes=*sim_sd_files.at(journal);
        // A torn block cannot be acknowledged even if some points were written.
        bytes.resize(track_format::header_bytes+track_format::block_header_bytes+2*sizeof(track_format::Record)+3);ok=false;
    }
    j.complete(ok&&!ambiguous);
}
void drain(){
    for(unsigned i=0;track_logger_running()&&i<100;++i){
        if(job.data)finish_job();
        tick();
    }
    CHECK(!track_logger_running());
}
unsigned saved_points(){
    unsigned n=0;
    for(const auto& entry:sim_sd_files)if(entry.first.size()>4&&entry.first.substr(entry.first.size()-4)==".gpx"){
        CHECK(entry.second);
        auto& xml=*entry.second;size_t pos=0;while((pos=xml.find("<trkpt ",pos))!=std::string::npos){++n;++pos;}
    }
    for(const auto& entry:sim_sd_files)if(track_format::native_name(entry.first.c_str())&&entry.first!=journal){
        auto file=SD.open(entry.first.c_str(),FILE_READ);track_format::Header h;track_format::Block b;
        CHECK(track_format::read_header(file,h));unsigned count=0;
        for(;;){auto rc=track_format::read_block(file,b,count,h.version);if(rc==track_format::Read::End)break;CHECK(rc==track_format::Read::Ready);for(unsigned i=0;i<b.count();++i)n+=!b.records[i].pause();count+=b.count();}
    }
    return n;
}
void start(unsigned interval=1){
    track_logger_start(interval);CHECK(job.data&&owner);finish_job();tick();CHECK(track_logger_status().points==1);
}
}
extern "C" uint32_t lv_tick_get(){return clock_ms;}
bool gps_manager_acquire(GpsClient){owner=true;return true;}
void gps_manager_release(GpsClient){owner=false;}
bool gps_manager_has_owner(GpsClient){return owner;}
GpsSnapshot gps_manager_fix(){return fix;}
bool tool_policy_enabled(const char*){return true;}
void crash_mark(CrashLane,const char*,const char*,const char*){}
double geo_distance_m(double a,double b,double c,double d){return maps::route_distance({a,b},{c,d});}
void maps::notify_map_change(const char*){}
bool storage_local_acquire(){return readable;}
void storage_local_release(){}
bool storage_ensure_map_folders(){return true;}
bool storage_path_missing(const char* p){return !stat_failure&&!SD.exists(p);}
void* storage_allocate(size_t n){return std::malloc(n);}
StorageStats storage_stats(){StorageStats s;s.accepting=true;s.media_generation=1;return s;}
bool storage_submit_owned_completion(const char*,void* p,size_t n,StorageJobFn f,uint32_t,StorageCompletionFn c,StoragePriority){
    if(reject){std::free(p);return false;}CHECK(!job.data);job={p,n,f,c};return true;
}
int main(){
    fix.valid=true;fix.satellites=8;fix.lat=35;fix.lon=-80;
    CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Clear&&!track_logger_status().recovery_required);
    readable=false;CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Unavailable);readable=true;
    stat_failure=true;CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Unavailable);stat_failure=false;
    start();
    const auto header=*sim_sd_files.at(journal);
    for(unsigned i=0;i<59;++i)tick(1000);
    CHECK(track_logger_status().points==60&&track_logger_status().unsaved_points==60);
    CHECK(!job.data&&*sim_sd_files.at(journal)==header);
    reject=true;tick(1000);CHECK(!job.data&&track_logger_status().points==61);
    reject=false;tick(1000);CHECK(job.data);
    const auto before=track_logger_live_view().count;
    tick(1000);tick(1000);CHECK(track_logger_live_view().count==before+2);
    CHECK(track_logger_status().persisted_points==0);
    finish_job();tick();CHECK(track_logger_status().persisted_points==62&&track_logger_status().unsaved_points==2);
    track_logger_stop();CHECK(!owner&&!track_logger_live_view().active);
    drain();CHECK(saved_points()==65&&track_logger_status().unsaved_points==0); // terminal observation after last checkpoint
    // Ambiguous partial batch: retain RAM, verify complete prefix, and
    // finalize remaining samples separately without replaying the prefix.
    start();for(unsigned i=0;i<4;++i)tick(1000);
    track_logger_stop();if(!job.data)tick();CHECK(job.data);finish_job(true);tick();
    CHECK(!track_logger_running()&&track_logger_status().unsaved_points==5&&track_logger_status().recovery_required);
    CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Required);
    track_logger_recover();drain();
    CHECK(saved_points()==70&&track_logger_status().unsaved_points==0);
    // Entire ambiguous block persisted: recover without duplicating RAM.
    start();for(unsigned i=0;i<4;++i)tick(1000);track_logger_stop();if(!job.data)tick();finish_job(false,true);tick();
    CHECK(track_logger_status().unsaved_points==5);track_logger_recover();drain();
    CHECK(saved_points()==75&&track_logger_status().unsaved_points==0);
    // Rotate at 8000 actual points, not wire records. Keep publishing live
    // samples while the old part's checkpoint/rotation is still pending.
    fix.external=true;fix.external_max_age_ms=5000;fix.accuracy_valid=true;fix.accuracy_m=3;fix.utc=1800000000;
    start();CHECK(track_logger_live_view().utc&&track_logger_live_view().utc[0]==fix.utc);
    track_logger_pause();fix.utc+=5;tick(5000,true,0);track_logger_pause();CHECK(!track_logger_status().paused);
    for(unsigned i=1;i<7999;++i){++fix.utc;tick(1000);while(job.data){finish_job();tick();}}
    ++fix.utc;tick(1000);CHECK(job.data&&track_logger_live_view().count==8000&&track_logger_live_view().utc[7999]==fix.utc);
    const auto last_old=track_logger_live_view().points[7999].lat_e7;
    ++fix.utc;tick(1000);const auto first_new_utc=fix.utc;
    auto live=track_logger_live_view();CHECK(live.count==1&&live.utc[0]==first_new_utc&&live.points[0].starts_segment&&live.points[0].lat_e7!=last_old);
    while(job.data){finish_job();tick();}
    CHECK(track_logger_live_view().count==1&&track_logger_live_view().utc[0]==first_new_utc&&saved_points()==8075&&owner);
    for(unsigned i=8001;i<8200;++i){++fix.utc;tick(1000);while(job.data){finish_job();tick();}}
    CHECK(track_logger_status().recording&&track_logger_status().points==8200);
    live=track_logger_live_view();CHECK(live.count==200&&live.utc[0]==first_new_utc&&live.utc[199]==fix.utc);
    track_logger_stop();drain();
    CHECK(saved_points()==8275&&!SD.exists(journal)&&track_logger_status().unsaved_points==0);
    unsigned old_parts=0,new_parts=0;
    for(const auto& entry:sim_sd_files){if(!track_format::native_name(entry.first.c_str()))continue;
        auto file=SD.open(entry.first.c_str(),FILE_READ);track_format::Header h;track_format::Block block;
        CHECK(track_format::read_header(file,h));unsigned seq=0,points_in_file=0,pause_count=0;uint32_t first_utc=0;
        while(track_format::read_block(file,block,seq,h.version)==track_format::Read::Ready){for(unsigned i=0;i<block.count();++i){const auto& r=block.records[i];if(r.pause())++pause_count;else{if(!points_in_file){first_utc=r.utc();CHECK(r.split());}++points_in_file;}}seq+=block.count();}
        if(first_utc==1800000000){CHECK(points_in_file==8000&&pause_count==1);++old_parts;}
        if(first_utc==first_new_utc){CHECK(points_in_file==200&&!pause_count);++new_parts;}
    }CHECK(old_parts==1&&new_parts==1);
    fix.external=false;fix.accuracy_valid=false;
    // Four hours, 5 s interval: exact samples, small file, no GPX rewrite.
    size_t before_bytes=0;for(const auto& e:sim_sd_files)if(e.second)before_bytes+=e.second->size();
    track_logger_start(5);CHECK(job.data);finish_job();tick();
    for(unsigned i=0;i<14400;++i){tick(1000);while(job.data){finish_job();tick();}}
    CHECK(track_logger_status().points>=2880&&track_logger_status().points<=2881);
    const auto sampled=track_logger_status().points;track_logger_stop();const auto points=track_logger_status().points;drain();
    CHECK(points>=sampled&&points<=sampled+1&&saved_points()==8275+points);
    size_t after_bytes=0;for(const auto& e:sim_sd_files)if(e.second)after_bytes+=e.second->size();
    std::printf("4h/5s: %u points, %zu bytes\n",points,after_bytes-before_bytes);
    CHECK(after_bytes-before_bytes<55000);
    // Multiple exact boundaries, with no next sample admitted until the
    // rotation completes: the old trail clears, and GPS remains owned.
    const unsigned rotation_count=2*track_recording_part_points+5;
    start();for(unsigned i=1;i<rotation_count;++i){tick(1000);while(job.data){finish_job();tick();}
        if((i+1)%track_recording_part_points==0)CHECK(track_logger_live_view().count==0&&track_logger_status().persisted_points==i+1&&owner);}
    CHECK(track_logger_live_view().count==5&&track_logger_live_view().points[0].starts_segment);
    CHECK(track_logger_status().points==rotation_count);track_logger_stop();drain();
    auto total_saved=8275+points+rotation_count;CHECK(saved_points()==total_saved);
    // An ambiguous rename during rotation must preserve queued points of
    // the next part, validate the published old file, and avoid duplicates.
    start();for(unsigned i=1;i<track_recording_part_points;++i){tick(1000);if(i+1<track_recording_part_points)while(job.data){finish_job();tick();}}
    CHECK(job.data&&track_logger_live_view().count==track_recording_part_points);
    tick(1000);CHECK(track_logger_live_view().count==1);
    while(track_logger_status().persisted_points<track_recording_part_points){CHECK(job.data);finish_job();tick();}
    CHECK(job.data&&track_logger_status().unsaved_points==1);finish_job(false,true);tick();
    CHECK(!track_logger_running()&&track_logger_status().recovery_required&&track_logger_status().unsaved_points==1&&!owner&&!track_logger_live_view().utc);
    CHECK(saved_points()==total_saved+track_recording_part_points);
    track_logger_recover();drain();total_saved+=track_recording_part_points+1;
    CHECK(saved_points()==total_saved&&!SD.exists(journal)&&!track_logger_status().recovery_required);
    // A fresh observation every 5 s at an identical location must not
    // grow either the live track or the SD queue, nor invalidate its frame.
    start(5);const auto origin=fix.lat;const auto stationary_revision=track_logger_live_view().revision;
    for(unsigned i=0;i<24;++i){
        tick(5000,true,0);if(job.data){finish_job();tick(100,true,0);}
        CHECK(track_logger_status().points==1&&track_logger_live_view().count==1&&track_logger_live_view().revision==stationary_revision);
        CHECK(track_logger_status().distance_m==0);
    }
    CHECK(track_logger_status().persisted_points==1&&track_logger_status().unsaved_points==0&&!job.data);
    CHECK(sim_sd_files.at(journal)->size()==track_format::header_bytes+track_format::block_header_bytes+sizeof(track_format::Record));
    // Small cumulative movement: compare with the last stored position,
    // not the latest observation. Only the third step crosses 3 m.
    tick(5000,true,0.00001);tick(5000,true,0.00001);
    CHECK(track_logger_status().points==1&&track_logger_live_view().revision==stationary_revision);
    tick(5000,true,0.00001);
    CHECK(track_logger_status().points==2&&track_logger_live_view().count==2&&track_logger_live_view().revision==stationary_revision+1);
    CHECK(track_logger_status().distance_m>=3&&track_logger_status().distance_m<4&&track_logger_status().unsaved_points==1);
    // Pause/resume at the same coordinates still records a segment boundary.
    track_logger_pause();tick(5000,true,0);track_logger_pause();tick(5000,true,0);
    CHECK(track_logger_status().points==3&&track_logger_live_view().points[2].starts_segment);
    tick(5000,true,0);CHECK(track_logger_status().points==3);
    // Retracing a real journey is not globally deduplicated.
    tick(5000,true,origin-fix.lat);
    CHECK(track_logger_status().points==4&&track_logger_live_view().points[3].lat_e7==track_logger_live_view().points[0].lat_e7);
    // A genuine fix interruption must separate the next valid point even
    // if the receiver reacquires at exactly the same location.
    tick(16000,false,0);tick(1000,true,0);
    CHECK(track_logger_status().points==5&&track_logger_live_view().points[4].starts_segment);
    track_logger_stop();drain();total_saved+=5;
    CHECK(saved_points()==total_saved&&!SD.exists(journal));
    // Stop while stationary: use the latest authorized observation, even
    // before the next five-second sampling deadline, and keep its true UTC.
    fix.external=true;fix.external_max_age_ms=5000;fix.accuracy_valid=true;fix.accuracy_m=3;fix.utc=1900000000;
    start(5);const auto stop_origin=track_logger_live_view().points[0];
    fix.utc+=5;tick(5000,true,0);
    CHECK(track_logger_status().points==1);
    fix.utc+=1;tick(1000,true,0.000005);
    const auto last_utc=fix.utc;const int32_t last_lat=int32_t(std::llround(fix.lat*1e7));
    CHECK(track_logger_status().points==1&&track_logger_live_view().count==1);
    track_logger_stop();CHECK(track_logger_status().points==2&&!track_logger_live_view().active);
    drain();total_saved+=2;CHECK(saved_points()==total_saved);
    bool checked_terminal=false;
    for(const auto& entry:sim_sd_files){
        if(!track_format::native_name(entry.first.c_str()))continue;
        auto file=SD.open(entry.first.c_str(),FILE_READ);track_format::Header h;track_format::Block block;
        CHECK(track_format::read_header(file,h));
        if(track_format::read_block(file,block,0,h.version)!=track_format::Read::Ready||block.records[0].utc()!=1900000000)continue;
        CHECK(block.count()==2&&block.records[0].lat()==stop_origin.lat_e7&&block.records[1].lat()==last_lat&&block.records[1].utc()==last_utc&&block.records[1].external()&&!block.records[1].split());
        checked_terminal=true;
    }
    CHECK(checked_terminal);
    // Actual external UTC advances with the simulated clock. A pause entry
    // belongs to the same verified journal batch but never counts as a GPS
    // observation. Recover a fully written, ambiguously acknowledged batch.
    fix.utc=1900001000;start(5);track_logger_pause();
    fix.utc+=600;tick(600000,true,0);if(job.data){finish_job();track_logger_tick();}track_logger_pause();CHECK(!track_logger_status().paused);
    fix.utc+=5;tick(5000,true,0);CHECK(track_logger_status().points==2&&job.data);
    finish_job(false,true);tick(100,true,0);CHECK(track_logger_status().recovery_required&&track_logger_status().unsaved_points==1);
    track_logger_recover();drain();total_saved+=2;CHECK(saved_points()==total_saved);
    unsigned pauses=0;for(const auto& entry:sim_sd_files){if(!track_format::native_name(entry.first.c_str()))continue;
        auto file=SD.open(entry.first.c_str(),FILE_READ);track_format::Header h;track_format::Block block;
        CHECK(track_format::read_header(file,h));unsigned seq=0;
        while(track_format::read_block(file,block,seq,h.version)==track_format::Read::Ready){
            for(unsigned i=0;i<block.count();++i)if(block.records[i].pause()&&block.records[i].pause_start()==1900001000){CHECK(h.version==track_format::pause_version&&block.records[i].pause_end()==1900001600);++pauses;}
            seq+=block.count();
        }
    }CHECK(pauses==1);
    // Expired external data must not become a fake endpoint.
    fix.utc+=100;start(5);fix.utc+=5;tick(5000,true,0);tick(6000,false,0);
    CHECK(track_logger_status().points==1);
    track_logger_stop();drain();++total_saved;CHECK(saved_points()==total_saved);
    fix.external=false;fix.accuracy_valid=false;
    // The latest eligible internal observation may be retained if GPS is
    // subsequently lost; its original acquisition time is not replaced.
    start(5);tick(5000,true,0);tick(6000,false,0);track_logger_stop();
    CHECK(track_logger_status().points==2);drain();total_saved+=2;CHECK(saved_points()==total_saved);
    // Stopping a paused session must not record movement during the pause.
    start(5);track_logger_pause();tick(5000,true,0.001);
    track_logger_stop();CHECK(track_logger_status().points==1);
    drain();++total_saved;CHECK(saved_points()==total_saved);
    // No valid observation at all: do not fabricate start or stop points.
    track_logger_start(5);CHECK(job.data);finish_job();tick(100,false,0);
    track_logger_stop();drain();CHECK(saved_points()==total_saved);
    // Stop before the asynchronous journal-opening job finishes: a valid
    // observation still survives, without requiring synchronous SD I/O.
    fix.valid=true;fix.fix_ms=clock_ms;
    track_logger_start(5);CHECK(job.data);track_logger_stop();
    CHECK(track_logger_status().points==1&&track_logger_status().unsaved_points==1);
    drain();++total_saved;CHECK(saved_points()==total_saved);
    // An occupied normal queue must still have space for the endpoint,
    // even when all 256 normal records are awaiting SD admission.
    start();reject=true;for(unsigned i=1;i<256;++i)tick(1000);
    CHECK(!job.data&&track_logger_status().points==256&&track_logger_status().unsaved_points==256);
    tick(100,true,0);track_logger_stop();
    CHECK(track_logger_status().points==257&&track_logger_status().unsaved_points==257);
    reject=false;drain();total_saved+=257;CHECK(saved_points()==total_saved);
    // Stationary reminder is independent of the SD checkpoint and of the
    // 5 s sampling filter. It never changes the recording or live geometry.
    start(5);const auto reminder_revision=track_logger_live_view().revision;
    auto still=[&](unsigned steps){for(unsigned i=0;i<steps;++i){tick(5000,true,0);if(job.data){finish_job();track_logger_tick();}}};
    tick(5000,true,0.00001);tick(5000,true,-0.00001); // within the 3 m anchor
    still(177);CHECK(!track_logger_stationary_reminder_pending());
    still(1);CHECK(track_logger_stationary_reminder_pending()&&track_logger_status().recording&&!track_logger_status().paused);
    CHECK(track_logger_status().points==1&&track_logger_live_view().revision==reminder_revision);
    track_logger_dismiss_stationary_reminder();still(180);
    CHECK(!track_logger_stationary_reminder_pending()&&track_logger_status().points==1);
    // Movement rearms it, but not until a full new 15-minute episode.
    tick(5000,true,0.00004);still(179);CHECK(!track_logger_stationary_reminder_pending());
    still(1);CHECK(track_logger_stationary_reminder_pending());
    track_logger_pause();CHECK(!track_logger_stationary_reminder_pending()&&track_logger_status().paused);
    still(180);CHECK(!track_logger_stationary_reminder_pending());
    track_logger_pause();still(1);still(179);CHECK(!track_logger_stationary_reminder_pending());
    still(1);CHECK(track_logger_stationary_reminder_pending());
    // Stale/no-fix time does not prove that the watch remained stationary.
    tick(15000,false,0);CHECK(!track_logger_stationary_reminder_pending());
    still(1);clock_ms+=900000;track_logger_tick();CHECK(!track_logger_stationary_reminder_pending());
    if(job.data){finish_job();track_logger_tick();}
    still(1);still(179);CHECK(!track_logger_stationary_reminder_pending());
    still(1);CHECK(track_logger_stationary_reminder_pending());
    track_logger_stop();CHECK(!track_logger_stationary_reminder_pending());
    total_saved+=track_logger_status().points;drain();CHECK(saved_points()==total_saved);
    // The 60-minute boundary uses the same anchor and ignores Cancel.
    start(5);still(180);CHECK(track_logger_stationary_reminder_pending());
    track_logger_dismiss_stationary_reminder();still(539);
    CHECK(track_logger_status().recording&&track_logger_status().points==1&&!track_logger_stationary_reminder_pending());
    CHECK(track_logger_auto_stop_notice()==TrackAutoStopNotice::None);
    tick(5000,true,0);
    CHECK(!track_logger_status().recording&&!owner&&!track_logger_live_view().active&&track_logger_status().points==2);
    CHECK(track_logger_auto_stop_notice()==TrackAutoStopNotice::Finalizing);
    drain();total_saved+=2;CHECK(saved_points()==total_saved&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Saved);
    track_logger_dismiss_auto_stop_notice();CHECK(track_logger_auto_stop_notice()==TrackAutoStopNotice::None);
    // Movement between 3 and 10 m resets only the reminder, never the
    // independent one-hour anchor. Recording continues until exactly 60 min.
    start(5);
    for(unsigned i=0;i<719;++i){tick(5000,true,i%2?-0.00005:0.00005);if(job.data){finish_job();track_logger_tick();}CHECK(track_logger_status().recording&&!track_logger_stationary_reminder_pending());}
    tick(5000,true,-0.00005);CHECK(!track_logger_status().recording&&!owner&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Finalizing);
    const auto drift_points=track_logger_status().points;drain();total_saved+=drift_points;CHECK(saved_points()==total_saved&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Saved);
    track_logger_dismiss_auto_stop_notice();
    // Movement, pause/resume and a missing-fix gap must each start a fresh
    // 60-minute episode. A paused recording never automatically stops.
    start(5);still(719);CHECK(track_logger_status().recording);
    tick(5000,true,0.00010);still(719);CHECK(track_logger_status().recording);
    track_logger_pause();still(721);CHECK(track_logger_status().recording&&track_logger_status().paused);
    track_logger_pause();still(1);still(719);CHECK(track_logger_status().recording);
    tick(15000,false,0);clock_ms+=3600000;track_logger_tick();CHECK(track_logger_status().recording);
    if(job.data){finish_job();track_logger_tick();}
    still(1);still(719);CHECK(track_logger_status().recording&&track_logger_stationary_reminder_pending());
    // Even with the reminder still pending, Stop must occur at 60 minutes.
    // An ambiguous SD result cannot be advertised as saved.
    tick(5000,true,0);CHECK(!track_logger_status().recording&&!owner&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Finalizing);
    CHECK(job.data);finish_job(false,true);tick();
    CHECK(!track_logger_running()&&track_logger_auto_stop_notice()==TrackAutoStopNotice::RecoveryRequired);
    const auto auto_points=track_logger_status().points;
    track_logger_recover();CHECK(track_logger_auto_stop_notice()==TrackAutoStopNotice::Finalizing);drain();
    total_saved+=auto_points;CHECK(saved_points()==total_saved&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Saved);
    track_logger_dismiss_auto_stop_notice();CHECK(track_logger_auto_stop_notice()==TrackAutoStopNotice::None);
    // Even a stalled accepted journal-open job cannot keep the tracker or
    // GPS lease running past the stationary limit. Finish in queue order.
    track_logger_start(5);CHECK(job.data&&owner);tick(100,true,0);
    for(unsigned i=0;i<719;++i)tick(5000,true,0);
    CHECK(track_logger_status().recording&&track_logger_status().points==0);
    tick(5000,true,0);
    CHECK(!track_logger_status().recording&&!owner&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Finalizing&&track_logger_status().points==1);
    drain();++total_saved;CHECK(saved_points()==total_saved&&track_logger_auto_stop_notice()==TrackAutoStopNotice::Saved);
    track_logger_dismiss_auto_stop_notice();
    // Reboot/disk-only recovery: one valid block and a torn next block.
    auto f=SD.open(journal,FILE_WRITE);CHECK(track_format::write_header(f,{0,999,5}));
    track_format::Record records[2]={track_format::make(350000000,-800000000,1700000000,-234,true,true,true),track_format::make(350000001,-800000000,1700000005,0,false,false,false)};
    track_format::Block b;CHECK(track_format::prepare(b,0,records,2)&&track_format::write_block(f,b));
    CHECK(track_format::prepare(b,2,records,2)&&f.write(b.header,track_format::block_header_bytes)==track_format::block_header_bytes);f.close();
    CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Required&&!track_logger_status().recovery_required);
    track_logger_recover();drain();CHECK(!SD.exists(journal)&&saved_points()==total_saved+2&&track_logger_probe_recovery()==TrackRecoveryCheck::Clear);
    // Version 2 disk-only recovery keeps CRC-protected metadata in a
    // durable prefix, ignores a torn next entry and preserves real points.
    f=SD.open(journal,FILE_WRITE);CHECK(track_format::write_header(f,{0,996,5,track_format::pause_version}));
    track_format::Record mixed[]={records[0],track_format::make_pause(1700000001,1700000004),records[1]};
    CHECK(track_format::prepare(b,0,mixed,3,track_format::pause_version)&&track_format::write_block(f,b));
    CHECK(track_format::prepare(b,3,mixed,3,track_format::pause_version)&&f.write(b.header,track_format::block_header_bytes)==track_format::block_header_bytes);f.close();
    track_logger_recover();drain();CHECK(!SD.exists(journal)&&saved_points()==total_saved+4);total_saved+=2;
    auto verified=SD.open("/maps/mapsdata/Tracks/Track-undated-996.trk",FILE_READ);track_format::Header vh;
    CHECK(track_format::read_header(verified,vh)&&vh.version==2&&track_format::read_block(verified,b,0,vh.version)==track_format::Read::Ready&&b.count()==3&&b.records[1].valid_pause());
    CHECK(track_format::read_block(verified,b,3,vh.version)==track_format::Read::End);verified.close();
    // No plausible coordinate can be manufactured from an invalid event.
    auto invalid=track_format::make_pause(1700000010,1700000000);CHECK(!invalid.valid_pause()&&!track_format::prepare(b,0,&invalid,1,track_format::pause_version));
    CHECK(!track_format::prepare(b,0,mixed,3,track_format::legacy_version));
    // Legacy journal survives the firmware upgrade.
    const char* legacy="/maps/mapsdata/Tracks/.recording";f=SD.open(legacy,FILE_WRITE);
    const char* legacy_data="TRK1,0,998\n1,35.0,-80.0,1,12.3,1700000000,0\n";
    CHECK(f.write(reinterpret_cast<const uint8_t*>(legacy_data),strlen(legacy_data))==strlen(legacy_data));f.close();
    CHECK(track_logger_probe_recovery()==TrackRecoveryCheck::Required);
    track_logger_recover();drain();CHECK(!SD.exists(legacy)&&saved_points()==total_saved+3&&track_logger_probe_recovery()==TrackRecoveryCheck::Clear);
    // CRC failure in a complete block is not treated as a torn tail.
    f=SD.open(journal,FILE_WRITE);CHECK(track_format::write_header(f,{0,997,5})&&track_format::prepare(b,0,records,2));b.records[0].bytes[0]^=1;
    CHECK(track_format::write_block(f,b));f.close();track_logger_recover();drain();CHECK(SD.exists(journal));
}
