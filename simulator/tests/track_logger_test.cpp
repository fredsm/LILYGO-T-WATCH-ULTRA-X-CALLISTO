#include "../../src/track_logger.h"
#include "../../src/gps_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/crash_history.h"
#include "../../src/map_scope.h"
#include "../../src/map_gpx.h"
#include <SD.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();} } while(0)
namespace {
uint32_t clock_ms=100;
GpsSnapshot fix;
bool owner=false, reject=false;
struct Pending { void* data=nullptr;size_t size=0;StorageJobFn work=nullptr;StorageCompletionFn complete=nullptr; } job;
constexpr char journal[]="/maps/mapsdata/Tracks/.recording";
void tick(unsigned elapsed=100,bool location=true){
    clock_ms+=elapsed;
    fix.valid=location;fix.fix_ms=clock_ms;fix.lat+=0.000001;
    track_logger_tick();
}
void finish_job(bool partial=false){
    CHECK(job.data);auto j=job;job={};
    bool ok=j.work(maps::track_data_root,j.data,j.size);
    std::free(j.data);
    if(partial){
        CHECK(ok);
        auto& bytes=*sim_sd_files.at(journal);
        // Simulate two complete records followed by an interrupted third.
        size_t pos=0;for(int i=0;i<3;++i){pos=bytes.find('\n',pos);CHECK(pos!=std::string::npos);++pos;}
        bytes.resize(pos+3);ok=false;
    }
    j.complete(ok);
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
    return n;
}
void start(){
    track_logger_start(1);CHECK(job.data&&owner);finish_job();tick();CHECK(track_logger_status().points==1);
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
bool storage_local_acquire(){return true;}
void storage_local_release(){}
bool storage_ensure_map_folders(){return true;}
bool storage_path_missing(const char* p){return !SD.exists(p);}
void* storage_allocate(size_t n){return std::malloc(n);}
StorageStats storage_stats(){StorageStats s;s.accepting=true;s.media_generation=1;return s;}
bool storage_submit_owned_completion(const char*,void* p,size_t n,StorageJobFn f,uint32_t,StorageCompletionFn c,StoragePriority){
    if(reject){std::free(p);return false;}CHECK(!job.data);job={p,n,f,c};return true;
}
int main(){
    fix.valid=true;fix.satellites=8;fix.lat=35;fix.lon=-80;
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
    drain();CHECK(saved_points()==64&&track_logger_status().unsaved_points==0);
    // Ambiguous partial batch: retain RAM, verify complete prefix, and
    // finalize remaining samples separately without replaying the prefix.
    start();for(unsigned i=0;i<4;++i)tick(1000);
    track_logger_stop();if(!job.data)tick();CHECK(job.data);finish_job(true);tick();
    CHECK(!track_logger_running()&&track_logger_status().unsaved_points==5);
    track_logger_recover();drain();
    CHECK(saved_points()==69&&track_logger_status().unsaved_points==0);
    // Longer than one GPX loader limit. Preserve the overview and rotate
    // files while still logging, then drain every remaining sample.
    start();const auto first=track_logger_live_view().points[0];
    for(unsigned i=1;i<8200;++i){tick(1000);while(job.data){finish_job();tick();}}
    CHECK(track_logger_status().recording&&track_logger_status().points==8200);
    auto live=track_logger_live_view();CHECK(live.count<=8000&&live.count>4000&&live.points[0].lat_e7==first.lat_e7);
    track_logger_stop();drain();
    CHECK(saved_points()==8269&&!SD.exists(journal)&&track_logger_status().unsaved_points==0);
}
