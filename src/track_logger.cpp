#include "track_logger.h"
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
constexpr char journal[]="/maps/mapsdata/Tracks/.recording";
constexpr char temporary[]="/maps/mapsdata/Tracks/.finalizing";
constexpr unsigned limit=8000; // Below Maps GPX route_point_limit (8192).
enum class Action {Start,Sample,Finish};
struct Job {Action action;char line[160];};
TrackStatus state;
maps::RoutePoint* live_points=nullptr;
maps::RoutePoint pending_live_point{};
unsigned live_count=0;
uint32_t live_revision=0;
void live_release(){
    tw_memory::release(MemoryOwner::TrackLive,live_points,limit*sizeof(maps::RoutePoint));live_points=nullptr;live_count=0;++live_revision;
}
void live_begin(){
    live_release();
    // Optional PSRAM only; recording must never depend on this allocation.
    #ifndef TWATCH_SIMULATOR
    // Keep the normal Maps contiguous decode reserve after optional admission.
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<384*1024+limit*sizeof(maps::RoutePoint))return;
#endif
    live_points=static_cast<maps::RoutePoint*>(tw_memory::allocate(MemoryOwner::TrackLive,limit*sizeof(maps::RoutePoint)));
}
void live_publish(){
    if(state.recording&&live_points&&live_count<limit){
        new(live_points+live_count) maps::RoutePoint(pending_live_point);
        ++live_count;++live_revision;
    }
}
bool pending=false,stopping=false,segment=true,previous=false;
uint32_t generation=0,started=0,last_sample=0,last_fix=0;
bool last_external=false;
double prev_lat=0,prev_lon=0;
Action submitted;
std::atomic<bool> done{false},success{false};
bool write_text(File& file,const char* s){auto n=std::strlen(s);return file.write(reinterpret_cast<const uint8_t*>(s),n)==n;}
bool append(const char* s){auto f=SD.open(journal,FILE_APPEND);if(!f)return false;bool ok=write_text(f,s);f.flush();f.close();return ok;}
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
bool finish(){
    if(!SD.exists(journal))return true;
    auto in=SD.open(journal,FILE_READ);if(!in||in.size()>2*1024*1024)return false;
    Reader r{in};char line[160],name[80],path[192];unsigned long stamp=0;unsigned suffix=0;int end=0;
    if(!r.line(line,sizeof(line))||std::sscanf(line,"TRK1,%lu,%u%n",&stamp,&suffix,&end)!=2||line[end]||suffix>=1000)return false;
    track_name(name,sizeof(name),stamp,suffix);
    std::snprintf(path,sizeof(path),"%s/%s.gpx",maps::track_data_root,name);
    auto out=SD.open(temporary,FILE_WRITE);if(!out)return false;
    bool ok=write_text(out,"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"")&&write_text(out,data_format::track_creator)&&write_text(out,"\" xmlns=\"http://www.topografix.com/GPX/1/1\"><trk><name>")&&write_text(out,name)&&write_text(out,"</name>\n");
    unsigned count=0;
    while(ok&&r.line(line,sizeof(line))){
        unsigned split=0,alt_valid=0,external=0;double lat=0,lon=0,alt=0;unsigned long epoch=0;end=0;
        if(std::sscanf(line,"%u,%lf,%lf,%u,%lf,%lu%n",&split,&lat,&lon,&alt_valid,&alt,&epoch,&end)!=6||split>1||alt_valid>1||!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(alt)||std::fabs(lat)>90||std::fabs(lon)>180||count==limit){ok=false;break;}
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
    if(!count){SD.remove(temporary);return SD.remove(journal);}
    if(SD.exists(path)){
        // Restart after successful publish but before journal cleanup.
        if(!identical(temporary,path))return false;
        if(!SD.remove(temporary))return false;
    }else if(!SD.rename(temporary,path))return false;
    maps::notify_map_change(path);
    return SD.remove(journal);
}
bool work(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(Job))return false;StorageAccess lease;if(!lease)return false;
    auto& j=*static_cast<const Job*>(payload);
    crash_mark(CrashLane::Storage,"tool:gps/track","Track Logger","Recording journal");
    if(j.action==Action::Finish)return finish();
    if(j.action==Action::Sample)return SD.exists(journal)&&append(j.line);
    if(!storage_ensure_map_folders()||SD.exists(journal))return false;
    unsigned long stamp=std::strtoul(j.line,nullptr,10);
    for(unsigned i=0;i<1000;++i){
        char path[192],header[80],name[80];track_name(name,sizeof(name),stamp,i);std::snprintf(path,sizeof(path),"%s/%s.gpx",maps::track_data_root,name);
        if(SD.exists(path))continue;
        std::snprintf(header,sizeof(header),"TRK1,%lu,%u\n",stamp,i);
        return append(header);
    }return false;
}
void complete(bool ok){success.store(ok,std::memory_order_relaxed);done.store(true,std::memory_order_release);}
bool submit(Action a,const char* line=""){
    if(pending)return false;auto* j=static_cast<Job*>(storage_allocate(sizeof(Job)));if(!j)return false;
    j->action=a;std::snprintf(j->line,sizeof(j->line),"%s",line);submitted=a;done=false;pending=true;
    if(!storage_submit_owned_completion(maps::track_data_root,j,sizeof(Job),work,generation,complete)){pending=false;return false;}return true;
}
void fail(const char* msg){live_release();state.recording=state.paused=stopping=false;gps_manager_release(GpsClient::Track);state.message=msg;}
void finalize(){if(!pending&&stopping){stopping=false;if(!submit(Action::Finish))fail("Stopped - use Recover recording");else state.message="Saving GPX...";}}
}
TrackLiveView track_logger_live_view(){return {live_points,live_count,live_revision,state.recording};}
TrackStatus track_logger_status(){auto s=state;s.busy=pending||stopping;if(s.recording)s.elapsed_ms=millis()-started;return s;}
bool track_logger_running(){return state.recording||pending||stopping;}
void track_logger_start(unsigned interval){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    auto sd=storage_stats();if(!sd.accepting||!gps_manager_acquire(GpsClient::Track)){state.message="GPS or SD unavailable";return;}
    state=TrackStatus{};state.interval=interval==1||interval==15||interval==30?interval:5;
    generation=sd.media_generation;started=millis();last_sample=started-state.interval*1000;segment=true;previous=false;last_fix=UINT32_MAX;
    char stamp[32];auto now=time(nullptr);std::snprintf(stamp,sizeof(stamp),"%lu",now>=1577836800?static_cast<unsigned long>(now):0UL);
    if(!submit(Action::Start,stamp)){fail("SD unavailable");return;}
    state.recording=true;live_begin();state.message="Starting...";
}
void track_logger_pause(){
    if(!state.recording)return;
    state.paused=!state.paused;segment=true;previous=false;state.speed_kmph=0;
    state.message=state.paused?"Paused":"Waiting for GPS";
}
void track_logger_stop(){
    if(!state.recording)return;
    state.elapsed_ms=millis()-started;state.recording=state.paused=false;live_release();gps_manager_release(GpsClient::Track);
    stopping=true;state.message="Saving GPX...";finalize();
}
void track_logger_recover(){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    auto sd=storage_stats();generation=sd.media_generation;
    if(!sd.accepting||!submit(Action::Finish)){state.message="SD unavailable";return;}state.message="Recovering...";
}
void track_logger_tick(){
    if(pending&&done.load(std::memory_order_acquire)){
        pending=false;
        if(!success.load(std::memory_order_relaxed)||generation!=storage_stats().media_generation){fail("SD error / pending track - Recover");return;}
        if(submitted==Action::Finish)state.message="GPX saved / no pending recording";
        else if(submitted==Action::Start&&state.recording)state.message="Waiting for GPS";
        else if(submitted==Action::Sample)live_publish();
    }
    if(stopping){finalize();return;}
    if(!state.recording)return;
    static uint32_t last_check=0;const auto tick_now=millis();if(uint32_t(tick_now-last_check)<100)return;last_check=tick_now;
    const auto sd=storage_stats();
    if(generation!=sd.media_generation||!sd.accepting){fail("SD unavailable - use Recover recording");return;}
    if(!gps_manager_has_owner(GpsClient::Track)||!tool_policy_enabled("tool:gps/track")){track_logger_stop();return;}
    if(state.paused||pending)return;
    auto now=millis();auto f=gps_manager_fix();
    if(!f.navigation_ready(now)){segment=true;previous=false;state.speed_kmph=0;state.message="Waiting for GPS";return;}
    if(previous&&last_external!=f.external){segment=true;previous=false;last_fix=UINT32_MAX;}
    if(uint32_t(now-last_sample)<state.interval*1000||f.fix_ms==last_fix)return;
    last_sample=now;last_fix=f.fix_ms;last_external=f.external;
    char line[160];bool altitude=f.altitude_valid&&std::isfinite(f.altitude_m)&&std::fabs(f.altitude_m)<100000;
    auto epoch=f.external?static_cast<time_t>(f.utc):time(nullptr);std::snprintf(line,sizeof(line),"%u,%.7f,%.7f,%u,%.2f,%lu,%u\n",unsigned(segment),f.lat,f.lon,unsigned(altitude),altitude?f.altitude_m:0.,epoch>=1577836800?static_cast<unsigned long>(epoch):0UL,unsigned(f.external));
    if(!maps::route_point(f.lat,f.lon,pending_live_point)){segment=true;previous=false;return;}
    pending_live_point.starts_segment=segment;
    if(!submit(Action::Sample,line)){fail("SD queue unavailable - use Recover recording");return;}
    if(previous)state.distance_m+=geo_distance_m(prev_lat,prev_lon,f.lat,f.lon);
    prev_lat=f.lat;prev_lon=f.lon;previous=true;segment=false;state.speed_kmph=f.speed_valid&&std::isfinite(f.speed_kmph)?f.speed_kmph:0;
    ++state.points;state.message=f.external?"Recording (external GPS)":"Recording";
    if(state.points>=limit)track_logger_stop();
}
