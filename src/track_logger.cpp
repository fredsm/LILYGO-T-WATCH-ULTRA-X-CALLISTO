#include "track_logger.h"
#include "track_sampling.h"
#include "track_file.h"
#include <algorithm>
#include "data_format.h"
#include "gps_manager.h"
#include "storage_manager.h"
#include "crash_history.h"
#include "memory_manager.h"
#include "map_scope.h"
#include "tool_policy.h"
#include "car_finder.h"
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cmath>
#include <new>

namespace {
constexpr char journal[]="/maps/mapsdata/Tracks/.recording.trk";
constexpr char legacy_journal[]="/maps/mapsdata/Tracks/.recording";
constexpr char recovery_stage[]="/maps/mapsdata/Tracks/.recovering.trk";
constexpr char temporary[]="/maps/mapsdata/Tracks/.finalizing";
constexpr unsigned live_limit=track_recording_part_points,legacy_limit=8000;
constexpr unsigned wire_limit=track_format::file_point_limit; // retain the existing format/recovery limit
constexpr unsigned buffer_limit=256,batch_limit=64;
// One extra PSRAM record guarantees admission of the final observation
// even while the normal sample queue is completely full.
// Reserve space for rare completed manual pauses and the terminal point.
constexpr unsigned buffer_capacity=buffer_limit+8+1;
constexpr uint32_t checkpoint_ms=60000;
constexpr double min_track_movement_m=3.0;
enum class Action {Start,RecoverStart,Batch,Finish,Rotate,Recover,RecoverDisk};
using track_format::Record;
struct Job {Action action;unsigned count,confirmed,confirmed_points,suffix,interval;uint32_t confirmed_hash;size_t confirmed_bytes;unsigned long stamp;Record records[batch_limit];};
TrackStatus state;
maps::RoutePoint* live_points=nullptr;
maps::TrackProjected* live_projected=nullptr;
maps::TrackBounds* live_bounds=nullptr;
uint32_t* live_utc=nullptr;
constexpr unsigned live_blocks=(live_limit+maps::track_render_block-1)/maps::track_render_block;
Record* records=nullptr;
unsigned live_count=0,queued=0,queued_points=0,inflight=0,part_written=0,part_points=0,part_suffix=0;
// Admission-side part counters include pending samples. Storage drains the
// same ordered records and may lag the current live part by a checkpoint.
unsigned admitted_points=0,admitted_entries=0;
uint32_t pause_utc=0,pause_ms=0;
unsigned worker_suffix=0,worker_recovered=0;
size_t part_bytes=0,worker_header_bytes=0;
constexpr uint32_t initial_hash=2166136261u;
uint32_t part_hash=initial_hash;

unsigned long stamp=0;
uint32_t live_revision=0;
void live_clear(){live_count=0;++live_revision;}
void live_release(){
    tw_memory::release(MemoryOwner::TrackLive,live_points,live_limit*sizeof(maps::RoutePoint));live_points=nullptr;live_count=0;++live_revision;
    tw_memory::release(MemoryOwner::TrackLive,live_projected,live_limit*sizeof(maps::TrackProjected));live_projected=nullptr;
    tw_memory::release(MemoryOwner::TrackLive,live_bounds,live_blocks*sizeof(maps::TrackBounds));live_bounds=nullptr;
    tw_memory::release(MemoryOwner::TrackLive,live_utc,live_limit*sizeof(uint32_t));live_utc=nullptr;
}
void live_begin(){
    live_release();
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<384*1024+live_limit*sizeof(maps::RoutePoint))return;
#endif
    live_points=static_cast<maps::RoutePoint*>(tw_memory::allocate(MemoryOwner::TrackLive,live_limit*sizeof(maps::RoutePoint)));
    if(!live_points)return;
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)>=384*1024+live_limit*sizeof(maps::TrackProjected)+live_blocks*sizeof(maps::TrackBounds)){
#else
    {
#endif
    live_projected=static_cast<maps::TrackProjected*>(tw_memory::allocate(MemoryOwner::TrackLive,live_limit*sizeof(maps::TrackProjected)));
    if(live_projected)live_bounds=static_cast<maps::TrackBounds*>(tw_memory::allocate(MemoryOwner::TrackLive,live_blocks*sizeof(maps::TrackBounds)));
    }
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<384*1024+live_limit*sizeof(uint32_t))return;
#endif
    live_utc=static_cast<uint32_t*>(tw_memory::allocate(MemoryOwner::TrackLive,live_limit*sizeof(uint32_t)));
}
bool part_full(unsigned points,unsigned entries){return points>=track_recording_part_points||entries>=wire_limit;}
void next_live_part(){admitted_points=admitted_entries=0;live_clear();}
void admit_record(bool point){
    if(part_full(admitted_points,admitted_entries))next_live_part();
    ++admitted_entries;if(point)++admitted_points;
}
void live_publish(maps::RoutePoint point,uint32_t utc){
    if(!live_points||live_count>=live_limit)return;
    new(live_points+live_count) maps::RoutePoint(point);
    if(live_projected)live_projected[live_count]=maps::track_project(point);
    if(live_utc)live_utc[live_count]=utc;
    ++live_count;++live_revision;
    if(live_bounds){unsigned block=(live_count-1)/maps::track_render_block;live_bounds[block]=maps::track_bounds(live_projected,live_count,block);}
}
bool pending=false,stopping=false,previous=false,part_open=false,checkpoint=false,failed=false;
bool ambiguous_batch=false;
uint32_t generation=0,started=0,last_checkpoint=0,last_submit_attempt=0,stop_since=0;
double prev_lat=0,prev_lon=0;
TrackSampler sampler;
// Independent of the sampling deadline and SD checkpoint. Only actual,
// usable GPS observations count towards the stationary interval.
struct StationaryAnchor {
    enum class Observation {Ignored,Started,Continued};
    double lat=0,lon=0;
    uint32_t since=0,last=0;
    bool active=false,external=false;
    void reset(){active=false;}
    Observation observe(const GpsSnapshot& f,uint32_t now,double radius){
        if(active&&uint32_t(now-last)>=TrackSampler::gap_ms)reset();
        if(!f.navigation_ready(now)||uint32_t(now-f.fix_ms)>=TrackSampler::gap_ms)return Observation::Ignored;
        if(active&&external==f.external&&last==f.fix_ms)return Observation::Ignored;
        if(!active||external!=f.external||uint32_t(f.fix_ms-last)>=TrackSampler::gap_ms||
           ((lat!=f.lat||lon!=f.lon)&&geo_distance_m(lat,lon,f.lat,f.lon)>=radius)){
            active=true;external=f.external;lat=f.lat;lon=f.lon;since=now;last=f.fix_ms;return Observation::Started;
        }
        last=f.fix_ms;
        return Observation::Continued;
    }
    bool elapsed(uint32_t now,uint32_t duration)const{return active&&uint32_t(now-last)<TrackSampler::gap_ms&&uint32_t(now-since)>=duration;}
};
struct StationaryReminder {
    StationaryAnchor reminder,auto_stop;
    bool ready=false,dismissed=false;
    void reset(){reminder.reset();auto_stop.reset();ready=dismissed=false;}
    bool observe(const GpsSnapshot& f,uint32_t now){
        using O=StationaryAnchor::Observation;
        const auto r=reminder.observe(f,now,3.0);
        if(!reminder.active||r==O::Started)ready=dismissed=false;
        if(r==O::Continued&&reminder.elapsed(now,15u*60u*1000u))ready=true;
        const auto a=auto_stop.observe(f,now,10.0);
        return a==O::Continued&&auto_stop.elapsed(now,60u*60u*1000u);
    }
} stationary;
TrackAutoStopNotice auto_stop_notice=TrackAutoStopNotice::None;
Action submitted;
std::atomic<bool> done{false},success{false};
// Called only on the UI task, with the caller guaranteeing buffer space.
// Start/normal samples and the terminal observation use the same wire
// encoding and distance accounting. Stop need not publish live geometry.
void append_sample(maps::RoutePoint point,double movement,uint32_t now,bool publish_live){
    const auto& c=sampler.candidate;
    const bool altitude=c.altitude_valid&&std::isfinite(c.altitude_m)&&std::fabs(c.altitude_m)<100000;
    admit_record(true);if(admitted_points==1)point.starts_segment=true;
    const uint32_t utc=sampler.utc>=track_format::min_utc&&sampler.utc<track_format::max_utc?uint32_t(sampler.utc):0;
    records[queued]=track_format::make(point.lat_e7,point.lon_e7,utc,
        altitude?int32_t(std::llround(c.altitude_m*100)):0,altitude,point.starts_segment,c.external);
    ++queued;++queued_points;++state.points;
    if(publish_live)live_publish(point,utc);
    state.distance_m+=movement;
    prev_lat=c.lat;prev_lon=c.lon;previous=true;
    sampler.recorded(now);
}
bool write_text(File& file,const char* s){auto n=std::strlen(s);return file.write(reinterpret_cast<const uint8_t*>(s),n)==n;}
struct Reader {
    File& f;uint8_t buf[512];size_t pos=0,n=0;bool invalid=false;
    int get(){if(pos==n){n=f.read(buf,sizeof(buf));pos=0;if(!n){if(f.position()<f.size())invalid=true;return -1;}}return buf[pos++];}
    bool line(char* out,size_t cap){size_t used=0;bool overflow=false;for(int c;(c=get())>=0;){if(c=='\n'){out[used]=0;if(overflow)invalid=true;return !overflow;}if(used+1<cap)out[used++]=char(c);else overflow=true;}return false;}
};
bool utc_time(time_t stamp,tm& out){
#ifdef _WIN32
    return gmtime_s(&out,&stamp)==0;
#else
    return gmtime_r(&stamp,&out)!=nullptr;
#endif
}
void track_name(char* name,size_t cap,unsigned long stamp,unsigned suffix){
    char date[32]="undated";time_t t=static_cast<time_t>(stamp);tm utc{};
    if(stamp>=1577836800UL&&utc_time(t,utc))std::strftime(date,sizeof(date),"%Y%m%d-%H%M%S", &utc);
    std::snprintf(name,cap,"Track-%s-%03u",date,suffix);
}
bool identical(const char* a,const char* b){
    auto x=SD.open(a,FILE_READ),y=SD.open(b,FILE_READ);
    if(!x||!y||x.size()!=y.size())return false;
    uint8_t left[512],right[512];size_t remaining=x.size();
    while(remaining){size_t n=remaining<sizeof(left)?remaining:sizeof(left);
        if(x.read(left,n)!=n||y.read(right,n)!=n||std::memcmp(left,right,n))return false;remaining-=n;
    }return true;
}
bool finish_legacy(){
    if(!SD.exists(legacy_journal))return storage_path_missing(legacy_journal);
    auto in=SD.open(legacy_journal,FILE_READ);if(!in||in.size()>2*1024*1024)return false;
    Reader r{in};char line[160],name[80],path[192];unsigned long stamp=0;unsigned suffix=0;int end=0;
    if(!r.line(line,sizeof(line))||std::sscanf(line,"TRK1,%lu,%u%n",&stamp,&suffix,&end)!=2||line[end]||suffix>=1000)return false;
    track_name(name,sizeof(name),stamp,suffix);
    std::snprintf(path,sizeof(path),"%s/%s.gpx",maps::track_data_root,name);
    auto out=SD.open(temporary,FILE_WRITE);if(!out)return false;
    bool ok=write_text(out,"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"")&&write_text(out,data_format::track_creator)&&write_text(out,"\" xmlns=\"http://www.topografix.com/GPX/1/1\"><trk><name>")&&write_text(out,name)&&write_text(out,"</name>\n");
    unsigned count=0;
    while(ok&&r.line(line,sizeof(line))){
        unsigned split=0,alt_valid=0,external=0;double lat=0,lon=0,alt=0;unsigned long epoch=0;end=0;
        if(std::sscanf(line,"%u,%lf,%lf,%u,%lf,%lu%n",&split,&lat,&lon,&alt_valid,&alt,&epoch,&end)!=6||split>1||alt_valid>1||!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(alt)||std::fabs(lat)>90||std::fabs(lon)>180||count==legacy_limit){ok=false;break;}
        if(line[end]){int tail=0;if(std::sscanf(line+end,",%u%n",&external,&tail)!=1||line[end+tail]||external>1){ok=false;break;}}
        if(!count||split){if(count)ok=write_text(out,"</trkseg>\n");ok=ok&&write_text(out,"<trkseg>\n");}
        char point[192];std::snprintf(point,sizeof(point),"<trkpt lat=\"%.7f\" lon=\"%.7f\">",lat,lon);ok=ok&&write_text(out,point);
        if(alt_valid){std::snprintf(point,sizeof(point),"<ele>%.2f</ele>",alt);ok=ok&&write_text(out,point);}
        if(epoch>=1577836800UL){time_t t=static_cast<time_t>(epoch);tm utc{};if(utc_time(t,utc)&&std::strftime(point,sizeof(point),"<time>%Y-%m-%dT%H:%M:%SZ</time>",&utc))ok=ok&&write_text(out,point);}
        if(external)ok=ok&&write_text(out,"<src>External GPS</src>");
        ok=ok&&write_text(out,"</trkpt>\n");++count;
    }
    ok=ok&&!r.invalid;
    if(count)ok=ok&&write_text(out,"</trkseg>\n");
    ok=ok&&write_text(out,"</trk></gpx>\n");out.flush();out.close();in.close();
    if(!ok){SD.remove(temporary);return false;}
    if(!count){SD.remove(temporary);return SD.remove(legacy_journal);}
    if(SD.exists(path)){
        // Restart after successful publish but before legacy_journal cleanup.
        if(!identical(temporary,path))return false;
        if(!SD.remove(temporary))return false;
    }else if(!SD.rename(temporary,path))return false;
    maps::notify_map_change(path);
    return SD.remove(legacy_journal);
}
// The legacy text journal is recoverable after an upgrade, but new recordings
// are native-only. The active file is already the final format; stop normally
// requires only validation and a same-directory rename.
void native_path(char (&path)[192],const track_format::Header& h){char name[80];track_name(name,sizeof(name),h.stamp,h.suffix);std::snprintf(path,sizeof(path),"%s/%s.trk",maps::track_data_root,name);}
bool same_header(const track_format::Header& h,const Job& j){return h.stamp==j.stamp&&h.suffix==j.suffix&&h.interval==j.interval&&h.version==track_format::pause_version;}
bool start_part(unsigned long session_stamp,unsigned interval){
    if(!storage_ensure_map_folders()||!storage_path_missing(journal)||!storage_path_missing(legacy_journal))return false;
    for(unsigned i=0;i<1000;++i){
        track_format::Header h{uint32_t(session_stamp),i,interval,track_format::pause_version};char path[192];native_path(path,h);
        if(!storage_path_missing(path)){if(SD.exists(path))continue;return false;}
        auto f=SD.open(journal,FILE_WRITE);if(!f)return false;
        bool ok=track_format::write_header(f,h);f.flush();f.close();if(!ok)return false;
        auto check=SD.open(journal,FILE_READ);track_format::Header got;
        ok=track_format::read_header(check,got)&&got.stamp==h.stamp&&got.suffix==h.suffix&&got.interval==h.interval&&got.version==h.version&&check.size()==track_format::header_bytes;
        check.close();if(!ok)return false;worker_suffix=i;worker_header_bytes=track_format::header_bytes;return true;
    }return false;
}
struct Scan {track_format::Header header;unsigned count=0,points=0;uint32_t hash=initial_hash;size_t bytes=track_format::header_bytes;bool partial=false;};
// A recovery scan accepts a torn *tail* only. A complete block must pass
// sequence, bounds, CRC and record checks. A RAM-backed recovery also proves
// the acknowledged prefix and any complete ambiguous batch, byte for byte.
bool scan_native(File& f,Scan& out,const Job* expected,bool allow_partial){
    if(!track_format::read_header(f,out.header)||(expected&&!same_header(out.header,*expected)))return false;
    auto* block=static_cast<track_format::Block*>(storage_allocate(sizeof(track_format::Block)));if(!block)return false;
    const auto media=storage_stats().media_generation;
    bool ok=true;bool prefix_checked=!expected||expected->confirmed==0;
    if(expected&&expected->confirmed==0&&(expected->confirmed_hash!=initial_hash||expected->confirmed_bytes!=track_format::header_bytes||expected->confirmed_points))ok=false;
    while(ok){
        if(!storage_stats().accepting||storage_stats().media_generation!=media){ok=false;break;}
        auto r=track_format::read_block(f,*block,out.count,out.header.version);
        if(r==track_format::Read::End)break;
        if(r==track_format::Read::Partial&&allow_partial){if(expected&&out.count>expected->confirmed){ok=false;break;}out.partial=true;break;}
        if(r!=track_format::Read::Ready){ok=false;break;}
        unsigned n=block->count();
        if(expected){
            if(out.count<expected->confirmed){if(n>expected->confirmed-out.count){ok=false;break;}}
            else if(out.count!=expected->confirmed||n!=expected->count||!n||memcmp(block->records,expected->records,n*sizeof(Record))){ok=false;break;}
        }
        for(unsigned i=0;i<n;++i)out.points+=!block->records[i].pause();
        out.hash=track_format::digest(block->records,n*sizeof(Record),out.hash);out.count+=n;out.bytes+=block->size();
        if(expected&&out.count==expected->confirmed){prefix_checked=out.hash==expected->confirmed_hash&&out.bytes==expected->confirmed_bytes&&out.points==expected->confirmed_points;if(!prefix_checked){ok=false;break;}}
    }
    std::free(block);return ok&&prefix_checked&&(!expected||out.count>=expected->confirmed)&&(!out.partial||allow_partial);
}
bool copy_prefix(const char* source,const char* target,size_t bytes){
    if(SD.exists(target)&&!SD.remove(target))return false;
    auto in=SD.open(source,FILE_READ),out=SD.open(target,FILE_WRITE);if(!in||!out)return false;
    auto* buf=static_cast<uint8_t*>(storage_allocate(1024));if(!buf)return false;bool ok=true;
    for(size_t left=bytes;left&&ok;){size_t n=std::min<size_t>(left,1024);ok=in.read(buf,n)==n&&out.write(buf,n)==n;left-=n;}
    out.flush();out.close();in.close();std::free(buf);return ok;
}
bool finish_native(const Job* expected,bool recover){
    char path[192];Scan scan;
    if(!SD.exists(journal)){
        if(!storage_path_missing(journal))return false;
        if(!expected)return true;
        // A previous rename may have succeeded despite an ambiguous result.
        track_format::Header h{uint32_t(expected->stamp),expected->suffix,expected->interval,track_format::pause_version};native_path(path,h);
        if(!SD.exists(path)){
            // An empty/metadata-only part may already have been discarded.
            // Never conclude that a point-bearing part was safely published.
            worker_recovered=0;return !expected->confirmed_points&&storage_path_missing(path);
        }
        auto final=SD.open(path,FILE_READ);bool ok=scan_native(final,scan,expected,false);final.close();
        if(ok)worker_recovered=scan.count-expected->confirmed;return ok;
    }
    auto in=SD.open(journal,FILE_READ);bool ok=scan_native(in,scan,expected,recover);in.close();if(!ok)return false;
    if(!scan.points){if(!SD.remove(journal))return false;worker_recovered=expected?scan.count-expected->confirmed:0;return true;}
    native_path(path,scan.header);
    const char* publish=journal;
    if(scan.partial){
        if(!copy_prefix(journal,recovery_stage,scan.bytes))return false;
        auto check=SD.open(recovery_stage,FILE_READ);Scan verified;ok=scan_native(check,verified,expected,false)&&verified.count==scan.count&&verified.hash==scan.hash&&verified.bytes==scan.bytes&&verified.header.stamp==scan.header.stamp&&verified.header.suffix==scan.header.suffix&&verified.header.interval==scan.header.interval&&verified.header.version==scan.header.version&&verified.points==scan.points;check.close();if(!ok)return false;
        publish=recovery_stage;
    }
    if(SD.exists(path)){
        if(!identical(publish,path))return false;
        if(!SD.remove(publish))return false;
    }else if(!SD.rename(publish,path))return false;
    // In a torn-tail recovery the original remains until publication succeeds.
    if(scan.partial&&!SD.remove(journal))return false;
    maps::notify_map_change(path);worker_recovered=expected?scan.count-expected->confirmed:0;return true;
}
bool work(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(Job))return false;StorageAccess lease;if(!lease)return false;
    auto& j=*static_cast<const Job*>(payload);
    crash_mark(CrashLane::Storage,"tool:gps/track","Track Logger","Recording journal");
    if(j.action==Action::Finish||j.action==Action::Rotate)return finish_native(&j,false);
    if(j.action==Action::Recover)return finish_native(&j,true);
    if(j.action==Action::RecoverDisk){
        if(SD.exists(legacy_journal)){if(!storage_path_missing(journal))return false;return finish_legacy();}
        if(!storage_path_missing(legacy_journal))return false;return finish_native(nullptr,true);
    }
    if(j.action==Action::Batch){
        if(!SD.exists(journal)||!j.count||j.count>batch_limit)return false;
        auto* block=static_cast<track_format::Block*>(storage_allocate(sizeof(track_format::Block)));if(!block)return false;
        bool ok=track_format::prepare(*block,j.confirmed,j.records,j.count,track_format::pause_version);
        // Validate identity and expected length before appending. Never retry
        // an ambiguous append; explicit recovery checks the complete prefix.
        auto check=SD.open(journal,FILE_READ);track_format::Header h;
        ok=ok&&track_format::read_header(check,h)&&same_header(h,j)&&check.size()==j.confirmed_bytes;check.close();
        if(ok){auto f=SD.open(journal,FILE_APPEND);ok=f&&f.size()==j.confirmed_bytes&&track_format::write_block(f,*block);if(f)f.flush();f.close();}
        if(ok){check=SD.open(journal,FILE_READ);ok=check&&check.size()==j.confirmed_bytes+block->size()&&check.seek(j.confirmed_bytes)&&track_format::read_block(check,*block,j.confirmed,track_format::pause_version)==track_format::Read::Ready&&block->count()==j.count&&!memcmp(block->records,j.records,j.count*sizeof(Record));check.close();}
        std::free(block);return ok;
    }
    if(j.action==Action::RecoverStart&&SD.exists(journal)){
        auto file=SD.open(journal,FILE_READ);track_format::Header h;
        if(!track_format::read_header(file,h)||file.size()!=track_format::header_bytes||h.stamp!=j.stamp||h.interval!=j.interval||h.version!=track_format::pause_version)return false;
        char path[192];native_path(path,h);if(!storage_path_missing(path))return false;
        worker_suffix=h.suffix;worker_header_bytes=track_format::header_bytes;return true;
    }
    return start_part(j.stamp,j.interval);
}
void complete(bool ok){success.store(ok,std::memory_order_relaxed);done.store(true,std::memory_order_release);}
bool submit(Action a,unsigned count=0){
    if(pending||count>batch_limit||count>queued)return false;
    auto* mem=storage_allocate(sizeof(Job));if(!mem)return false;
    auto* j=new(mem) Job{};
    j->action=a;j->count=count;j->confirmed=part_written;j->confirmed_points=part_points;j->suffix=part_suffix;j->interval=state.interval;j->confirmed_hash=part_hash;j->confirmed_bytes=part_bytes;j->stamp=stamp;
    if(count)std::memcpy(j->records,records,count*sizeof(Record));
    submitted=a;done=false;pending=true;
    if(!storage_submit_owned_completion(maps::track_data_root,j,sizeof(Job),work,generation,complete)){pending=false;return false;}
    if(a==Action::Batch)inflight=count;
    return true;
}
void acknowledge(unsigned n){
    if(n>queued)return;
    unsigned points=0;for(unsigned i=0;i<n;++i)points+=!records[i].pause();
    if(n)std::memmove(records,records+n,(queued-n)*sizeof(Record));
    queued-=n;queued_points-=points;state.persisted_points+=points;
}
void release_records(){std::free(records);records=nullptr;}
void fail(const char* msg){
    if(state.recording)state.elapsed_ms=millis()-started;
    stationary.reset();live_release();state.recording=state.paused=stopping=false;
    gps_manager_release(GpsClient::Track);failed=true;state.message=msg;
    if(auto_stop_notice==TrackAutoStopNotice::Finalizing)auto_stop_notice=TrackAutoStopNotice::RecoveryRequired;
}
void saved(){
    stopping=false;failed=false;part_open=false;checkpoint=false;ambiguous_batch=false;
    release_records();state.message="Track saved / no pending recording";
    if(auto_stop_notice==TrackAutoStopNotice::Finalizing)auto_stop_notice=TrackAutoStopNotice::Saved;
}
// Drive ordered work without blocking the UI or dropping samples on queue
// rejection. Accepted failures are never blindly retried.
void service_storage(uint32_t now){
    if(pending||failed||(!state.recording&&!stopping))return;
    if(!storage_stats().accepting||generation!=storage_stats().media_generation){
        fail("SD unavailable - Recover recording");return;
    }
    if(uint32_t(now-last_submit_attempt)<100)return;
    if(queued&&(stopping||queued>=buffer_limit||part_full(part_points+queued_points,part_written+queued)||uint32_t(now-last_checkpoint)>=checkpoint_ms))checkpoint=true;
    Action a=Action::Batch;unsigned n=0;
    if(!part_open){
        if(stopping&&!queued){saved();return;}
        a=Action::Start;
    }else if(part_full(part_points,part_written)){
        a=stopping&&!queued?Action::Finish:Action::Rotate;
    }else if(queued&&checkpoint){
        const unsigned cap=std::min(std::min(queued,batch_limit),wire_limit-part_written);
        // Pause metadata occupies wire entries, but never counts toward the
        // 8000 GPS-point limit. Stop this batch exactly at the boundary.
        unsigned points=part_points;
        while(n<cap&&points<track_recording_part_points){points+=!records[n].pause();++n;}
    }else if(stopping){a=Action::Finish;}
    else return;
    last_submit_attempt=now;
    if(!submit(a,n)){
        state.message="SD queue busy - RAM retained";
        if(stopping&&uint32_t(now-stop_since)>=10000)fail("SD queue unavailable - Recover");
    }
    else if(stopping)state.message="Saving track...";
}
}
TrackLiveView track_logger_live_view(){return {live_points,live_count,live_revision,state.recording,live_projected,live_bounds,live_utc};}
TrackStatus track_logger_status(){auto s=state;s.busy=pending||stopping;s.recovery_required=failed;s.unsaved_points=queued_points;if(s.recording)s.elapsed_ms=millis()-started;return s;}
bool track_logger_running(){return state.recording||pending||stopping;}
TrackRecoveryCheck track_logger_probe_recovery(){
    StorageAccess access;if(!access)return TrackRecoveryCheck::Unavailable;
    const bool native_missing=storage_path_missing(journal);
    if(!native_missing&&SD.exists(journal))return TrackRecoveryCheck::Required;
    const bool legacy_missing=storage_path_missing(legacy_journal);
    if(!legacy_missing&&SD.exists(legacy_journal))return TrackRecoveryCheck::Required;
    return native_missing&&legacy_missing?TrackRecoveryCheck::Clear:TrackRecoveryCheck::Unavailable;
}
bool track_logger_stationary_reminder_pending(){return state.recording&&!state.paused&&stationary.ready&&!stationary.dismissed&&stationary.reminder.elapsed(millis(),15u*60u*1000u);}
void track_logger_dismiss_stationary_reminder(){if(track_logger_stationary_reminder_pending())stationary.dismissed=true;}
TrackAutoStopNotice track_logger_auto_stop_notice(){return auto_stop_notice;}
void track_logger_dismiss_auto_stop_notice(){
    if(auto_stop_notice==TrackAutoStopNotice::Saved||auto_stop_notice==TrackAutoStopNotice::RecoveryRequired)auto_stop_notice=TrackAutoStopNotice::None;
}
void track_logger_start(unsigned interval){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    if(failed){state.message="Recover pending recording first";return;}
    auto sd=storage_stats();if(!sd.accepting||!gps_manager_acquire(GpsClient::Track)){state.message="GPS or SD unavailable";return;}
    records=static_cast<Record*>(storage_allocate(buffer_capacity*sizeof(Record)));
    if(!records){gps_manager_release(GpsClient::Track);state.message="Track RAM unavailable";return;}
    for(unsigned i=0;i<buffer_capacity;++i)new(records+i) Record{};
    state=TrackStatus{};state.interval=interval==1||interval==15||interval==30?interval:5;
    generation=sd.media_generation;started=millis();last_checkpoint=started;last_submit_attempt=started-100;
    sampler.begin(started,state.interval*1000);stationary.reset();previous=false;queued=queued_points=inflight=part_written=part_points=0;admitted_points=admitted_entries=0;pause_utc=pause_ms=0;
    part_open=checkpoint=ambiguous_batch=false;
    auto now=time(nullptr);stamp=now>=track_format::min_utc&&int64_t(now)<track_format::max_utc?static_cast<unsigned long>(now):0UL;
    if(!submit(Action::Start)){release_records();gps_manager_release(GpsClient::Track);state.message="SD queue unavailable";return;}
    state.recording=true;live_begin();state.message="Starting...";
}
void track_logger_pause(){
    if(!state.recording)return;
    const uint32_t now=millis();int64_t wall=time(nullptr);
    const auto fix=gps_manager_fix();
    if(fix.external&&fix.navigation_ready(now)&&fix.utc>=track_format::min_utc&&fix.utc<track_format::max_utc)
        wall=fix.utc+uint32_t(now-fix.fix_ms)/1000;
    const uint32_t utc=wall>=track_format::min_utc&&wall<track_format::max_utc?uint32_t(wall):0;
    if(!state.paused){pause_utc=utc;pause_ms=now;}
    else{
        // Only a valid, completed interval may be removed from playback.
        // A wall-clock correction/unknown UTC is not reliable pause evidence.
        const uint32_t elapsed=(now-pause_ms)/1000;
        if(pause_utc&&utc>pause_utc&&std::abs(int64_t(utc-pause_utc)-elapsed)<=2){
            // Keep one terminal-point slot. If SD is blocked and even the
            // small reserve is full, remain paused until storage drains.
            if(queued>=buffer_capacity-1){checkpoint=true;state.message="RAM full - wait to resume";return;}
            admit_record(false);records[queued++]=track_format::make_pause(pause_utc,utc);checkpoint=true;
        }
        pause_utc=pause_ms=0;
    }
    state.paused=!state.paused;stationary.reset();sampler.discontinuity();previous=false;state.speed_kmph=0;
    state.message=state.paused?"Paused":"Waiting for GPS";
}
void track_logger_stop(){
    if(!state.recording)return;
    const auto now=millis();
    // On an authorized, unpaused Stop, capture the latest eligible
    // observation even if it is within 3 m or before the next deadline.
    // A previously skipped observation retains its real acquisition time;
    // an already stored fix or a fix from a paused/revoked session does not.
    if(!state.paused&&gps_manager_has_owner(GpsClient::Track)&&tool_policy_enabled("tool:gps/track")){
        sampler.offer(gps_manager_fix(),now,time(nullptr));
        if(sampler.terminal_ready()&&queued<buffer_capacity){
            const auto& c=sampler.candidate;maps::RoutePoint point;
            if(maps::route_point(c.lat,c.lon,point)){
                point.starts_segment=sampler.split;
                const double movement=previous&&!point.starts_segment?geo_distance_m(prev_lat,prev_lon,c.lat,c.lon):0.0;
                append_sample(point,movement,now,false);
            }
        }
    }
    state.elapsed_ms=now-started;state.recording=state.paused=false;stationary.reset();live_release();gps_manager_release(GpsClient::Track);
    stopping=true;stop_since=now;checkpoint=true;state.message="Saving track...";
    service_storage(now);
}
void track_logger_recover(){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    auto sd=storage_stats();
    // Manual Recover may follow a remount. An open journal must match
    // its identity and confirmed-prefix checksum; with no open part a
    // new journal may be created only when absence is confirmed.
    generation=sd.media_generation;
    if(!sd.accepting){state.message="SD unavailable";return;}
    if(part_open){
        if(!submit(Action::Recover,ambiguous_batch?inflight:0)){state.message="SD queue unavailable";return;}
    }else if(queued){
        // No part is open. A new journal is safe only if none exists.
        if(!submit(Action::RecoverStart)){state.message="SD queue unavailable";return;}
    }else if(!submit(Action::RecoverDisk)){state.message="SD unavailable";return;}
    failed=false;stopping=true;stop_since=millis();checkpoint=true;state.message="Recovering...";
    if(auto_stop_notice==TrackAutoStopNotice::RecoveryRequired)auto_stop_notice=TrackAutoStopNotice::Finalizing;
}
void track_logger_tick(){
    const auto now=millis();
    if(pending&&done.load(std::memory_order_acquire)){
        pending=false;
        if(!success.load(std::memory_order_relaxed)||generation!=storage_stats().media_generation){
            if(submitted==Action::Batch)ambiguous_batch=true;
            fail("SD error - RAM retained; Recover recording");return;
        }
        if(stopping)stop_since=now;
        switch(submitted){
        case Action::Start:case Action::RecoverStart:part_open=true;part_written=part_points=0;part_hash=initial_hash;part_bytes=worker_header_bytes;part_suffix=worker_suffix;if(state.recording)state.message="Waiting for GPS";break;
        case Action::Batch:
            part_hash=track_format::digest(records,inflight*sizeof(Record),part_hash);part_bytes+=track_format::block_header_bytes+inflight*sizeof(Record);
            for(unsigned i=0;i<inflight;++i)part_points+=!records[i].pause();
            acknowledge(inflight);part_written+=inflight;inflight=0;
            if(!queued){checkpoint=false;last_checkpoint=now;}
            if(state.recording)state.message=state.paused?"Paused":"Recording";
            break;
        case Action::Recover:
            acknowledge(worker_recovered);inflight=0;ambiguous_batch=false;part_open=false;part_written=part_points=0;break;
        case Action::Rotate:
            // If no record of the next part was admitted while SD completed
            // the old one, clear its live geometry now. Otherwise it was
            // already cleared on admission; preserve the new part's points.
            if(state.recording&&part_full(admitted_points,admitted_entries))next_live_part();
            part_open=false;part_written=part_points=0;break;
        case Action::Finish:case Action::RecoverDisk:saved();break;
        }
    }
    if(state.recording){
        const auto sd=storage_stats();
        if(generation!=sd.media_generation||!sd.accepting){
            // Let an accepted job report its result before declaring failure.
            if(!pending)fail("SD unavailable - RAM retained; Recover recording");
            return;
        }
        if(!gps_manager_has_owner(GpsClient::Track)||!tool_policy_enabled("tool:gps/track")){track_logger_stop();return;}
        static uint32_t last_check=0;
        if(!state.paused&&uint32_t(now-last_check)>=100){
            last_check=now;const auto f=gps_manager_fix();
            if(stationary.observe(f,now)){
                auto_stop_notice=TrackAutoStopNotice::Finalizing;
                track_logger_stop();return;
            }
            // A pending journal-open job must not postpone the safety
            // deadline. Keep the normal sampling gate and storage ordering.
            if(!part_open&&!state.points){service_storage(now);return;}
            sampler.offer(f,now,time(nullptr));
            if(!f.navigation_ready(now)){state.speed_kmph=0;state.message="Waiting for GPS";}
            if(sampler.due(now,state.interval*1000)){
                const auto& c=sampler.candidate;maps::RoutePoint point;
                if(maps::route_point(c.lat,c.lon,point)){
                    point.starts_segment=sampler.split;
                    const bool connected=previous&&!point.starts_segment;
                    const double movement=connected?geo_distance_m(prev_lat,prev_lon,c.lat,c.lon):0.0;
                    // Filter before touching either the pending SD records or
                    // live geometry. Keep the last STORED position as the
                    // anchor so slow, cumulative motion is not lost. Real
                    // discontinuities and the first point always survive.
                    if(connected&&movement<min_track_movement_m){
                        state.speed_kmph=f.navigation_ready(now)&&c.speed_valid&&std::isfinite(c.speed_kmph)?c.speed_kmph:0;
                        if(queued<buffer_limit)state.message=c.external?"Recording (external GPS)":"Recording";
                        sampler.skipped(now);
                    }else if(queued>=buffer_limit){state.message="RAM full - waiting for SD";sampler.split=true;}
                    else{
                        state.speed_kmph=f.navigation_ready(now)&&c.speed_valid&&std::isfinite(c.speed_kmph)?c.speed_kmph:0;
                        append_sample(point,movement,now,true);state.message=c.external?"Recording (external GPS)":"Recording";
                    }
                }
            }
        }
    }
    service_storage(now);
}
