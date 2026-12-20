#include "track_logger.h"
#include "track_sampling.h"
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
constexpr char journal[]="/maps/mapsdata/Tracks/.recording";
constexpr char temporary[]="/maps/mapsdata/Tracks/.finalizing";
constexpr unsigned limit=8000; // Below Maps GPX route_point_limit (8192).
constexpr unsigned buffer_limit=256,batch_limit=64;
constexpr uint32_t checkpoint_ms=60000;
enum class Action {Start,Batch,Finish,Rotate,Recover};
struct Record {char line[112];};
struct Job {Action action;unsigned count,confirmed,suffix;uint32_t confirmed_hash;size_t confirmed_bytes;unsigned long stamp;Record records[batch_limit];};
TrackStatus state;
maps::RoutePoint* live_points=nullptr;
Record* records=nullptr;
unsigned live_count=0,queued=0,inflight=0,part_written=0,part_suffix=0;
unsigned worker_suffix=0,worker_recovered=0;
size_t part_bytes=0,worker_header_bytes=0;
constexpr uint32_t initial_hash=2166136261u;
uint32_t part_hash=initial_hash;
uint32_t hash_line(uint32_t h,const char* line){for(;*line&&*line!='\n';++line)h=(h^uint8_t(*line))*16777619u;return (h^uint8_t('\n'))*16777619u;}
unsigned long stamp=0;
uint32_t live_revision=0;
void live_release(){
    tw_memory::release(MemoryOwner::TrackLive,live_points,limit*sizeof(maps::RoutePoint));live_points=nullptr;live_count=0;++live_revision;
}
void live_begin(){
    live_release();
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<384*1024+limit*sizeof(maps::RoutePoint))return;
#endif
    live_points=static_cast<maps::RoutePoint*>(tw_memory::allocate(MemoryOwner::TrackLive,limit*sizeof(maps::RoutePoint)));
}
void live_publish(maps::RoutePoint point){
    if(!live_points)return;
    if(live_count==limit){
        // Compact only the acknowledged older half, retaining the whole
        // journey as an overview and the newest half at full resolution.
        // Propagate skipped discontinuities rather than inventing a bridge.
        constexpr unsigned old=limit/2;
        unsigned out=1;
        for(unsigned i=2;i<old;i+=2){
            auto point=live_points[i];
            point.starts_segment=point.starts_segment||live_points[i-1].starts_segment;
            live_points[out++]=point;
        }
        live_points[out++]=live_points[old-1];
        std::memmove(live_points+out,live_points+old,(live_count-old)*sizeof(*live_points));
        live_count=out+live_count-old;
    }
    new(live_points+live_count) maps::RoutePoint(point);
    ++live_count;++live_revision;
}
bool pending=false,stopping=false,previous=false,part_open=false,checkpoint=false,failed=false;
bool ambiguous_batch=false;
uint32_t generation=0,started=0,last_checkpoint=0,last_submit_attempt=0,stop_since=0;
double prev_lat=0,prev_lon=0;
TrackSampler sampler;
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
    if(!SD.exists(journal))return storage_path_missing(journal);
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
bool start_part(unsigned long session_stamp){
    if(!storage_ensure_map_folders()||!storage_path_missing(journal))return false;
    for(unsigned i=0;i<1000;++i){
        char path[192],header[80],name[80];track_name(name,sizeof(name),session_stamp,i);
        std::snprintf(path,sizeof(path),"%s/%s.gpx",maps::track_data_root,name);
        if(!storage_path_missing(path)){if(SD.exists(path))continue;return false;}
        std::snprintf(header,sizeof(header),"TRK1,%lu,%u\n",session_stamp,i);
        if(!append(header))return false;
        worker_suffix=i;worker_header_bytes=std::strlen(header);return true;
    }return false;
}
// Explicit recovery after an ambiguous batch: verify the journal identity
// and its complete unacknowledged lines before acknowledging any RAM data.
// A partial final line is ignored by finish(), never appended to.
bool recover_batch(const Job& j){
    auto f=SD.open(journal,FILE_READ);if(!f||f.size()>2*1024*1024)return false;
    Reader r{f};char line[160],header[80];
    std::snprintf(header,sizeof(header),"TRK1,%lu,%u",j.stamp,j.suffix);
    if(!r.line(line,sizeof(line))||std::strcmp(line,header))return false;
    unsigned n=0;uint32_t hash=initial_hash;
    while(r.line(line,sizeof(line))){
        if(n<j.confirmed)hash=hash_line(hash,line);
        else{
            const unsigned i=n-j.confirmed;
            if(i>=j.count||std::strlen(line)+1!=std::strlen(j.records[i].line)||
               std::strncmp(line,j.records[i].line,std::strlen(line)))return false;
        }
        if(++n>limit)return false;
    }
    if(r.invalid||n<j.confirmed||hash!=j.confirmed_hash)return false;
    f.close();
    if(!finish())return false;
    worker_recovered=n-j.confirmed;return true;
}
bool work(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(Job))return false;StorageAccess lease;if(!lease)return false;
    auto& j=*static_cast<const Job*>(payload);
    crash_mark(CrashLane::Storage,"tool:gps/track","Track Logger","Recording journal");
    if(j.action==Action::Finish||j.action==Action::Rotate)return finish();
    if(j.action==Action::Recover)return recover_batch(j);
    if(j.action==Action::Batch){
        if(!SD.exists(journal)||!j.count||j.count>batch_limit)return false;
        auto f=SD.open(journal,FILE_APPEND);if(!f||f.size()!=j.confirmed_bytes)return false;
        bool ok=true;for(unsigned i=0;ok&&i<j.count;++i)ok=write_text(f,j.records[i].line);
        f.flush();f.close();return ok;
    }
    return start_part(j.stamp);
}
void complete(bool ok){success.store(ok,std::memory_order_relaxed);done.store(true,std::memory_order_release);}
bool submit(Action a,unsigned count=0){
    if(pending||count>batch_limit||count>queued)return false;
    auto* mem=storage_allocate(sizeof(Job));if(!mem)return false;
    auto* j=new(mem) Job{};
    j->action=a;j->count=count;j->confirmed=part_written;j->suffix=part_suffix;j->confirmed_hash=part_hash;j->confirmed_bytes=part_bytes;j->stamp=stamp;
    if(count)std::memcpy(j->records,records,count*sizeof(Record));
    submitted=a;done=false;pending=true;
    if(!storage_submit_owned_completion(maps::track_data_root,j,sizeof(Job),work,generation,complete)){pending=false;return false;}
    if(a==Action::Batch)inflight=count;
    return true;
}
void acknowledge(unsigned n){
    if(n>queued)return;
    if(n)std::memmove(records,records+n,(queued-n)*sizeof(Record));
    queued-=n;state.persisted_points+=n;
}
void release_records(){std::free(records);records=nullptr;}
void fail(const char* msg){
    if(state.recording)state.elapsed_ms=millis()-started;
    live_release();state.recording=state.paused=stopping=false;
    gps_manager_release(GpsClient::Track);failed=true;state.message=msg;
}
void saved(){
    stopping=false;failed=false;part_open=false;checkpoint=false;ambiguous_batch=false;
    release_records();state.message="GPX saved / no pending recording";
}
// Drive ordered work without blocking the UI or dropping samples on queue
// rejection. Accepted failures are never blindly retried.
void service_storage(uint32_t now){
    if(pending||failed||(!state.recording&&!stopping))return;
    if(!storage_stats().accepting||generation!=storage_stats().media_generation){
        fail("SD unavailable - Recover recording");return;
    }
    if(uint32_t(now-last_submit_attempt)<100)return;
    if(queued&&(stopping||queued==buffer_limit||uint32_t(now-last_checkpoint)>=checkpoint_ms))checkpoint=true;
    Action a=Action::Batch;unsigned n=0;
    if(!part_open){
        if(stopping&&!queued){saved();return;}
        a=Action::Start;
    }else if(part_written==limit){
        a=stopping&&!queued?Action::Finish:Action::Rotate;
    }else if(queued&&checkpoint){
        n=std::min(std::min(queued,batch_limit),limit-part_written);
    }else if(stopping){a=Action::Finish;}
    else return;
    last_submit_attempt=now;
    if(!submit(a,n)){
        state.message="SD queue busy - RAM retained";
        if(stopping&&uint32_t(now-stop_since)>=10000)fail("SD queue unavailable - Recover");
    }
    else if(stopping)state.message="Saving GPX...";
}
}
TrackLiveView track_logger_live_view(){return {live_points,live_count,live_revision,state.recording};}
TrackStatus track_logger_status(){auto s=state;s.busy=pending||stopping;s.unsaved_points=queued;if(s.recording)s.elapsed_ms=millis()-started;return s;}
bool track_logger_running(){return state.recording||pending||stopping;}
void track_logger_start(unsigned interval){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    if(failed){state.message="Recover pending recording first";return;}
    auto sd=storage_stats();if(!sd.accepting||!gps_manager_acquire(GpsClient::Track)){state.message="GPS or SD unavailable";return;}
    records=static_cast<Record*>(storage_allocate(buffer_limit*sizeof(Record)));
    if(!records){gps_manager_release(GpsClient::Track);state.message="Track RAM unavailable";return;}
    for(unsigned i=0;i<buffer_limit;++i)new(records+i) Record{};
    state=TrackStatus{};state.interval=interval==1||interval==15||interval==30?interval:5;
    generation=sd.media_generation;started=millis();last_checkpoint=started;last_submit_attempt=started-100;
    sampler.begin(started,state.interval*1000);previous=false;queued=inflight=part_written=0;
    part_open=checkpoint=ambiguous_batch=false;
    auto now=time(nullptr);stamp=now>=1577836800?static_cast<unsigned long>(now):0UL;
    if(!submit(Action::Start)){release_records();gps_manager_release(GpsClient::Track);state.message="SD queue unavailable";return;}
    state.recording=true;live_begin();state.message="Starting...";
}
void track_logger_pause(){
    if(!state.recording)return;
    state.paused=!state.paused;sampler.discontinuity();previous=false;state.speed_kmph=0;
    state.message=state.paused?"Paused":"Waiting for GPS";
}
void track_logger_stop(){
    if(!state.recording)return;
    state.elapsed_ms=millis()-started;state.recording=state.paused=false;live_release();gps_manager_release(GpsClient::Track);
    stopping=true;stop_since=millis();checkpoint=true;state.message="Saving GPX...";
    service_storage(millis());
}
void track_logger_recover(){
    if(track_logger_running()||!tool_policy_enabled("tool:gps/track"))return;
    auto sd=storage_stats();
    // Manual Recover may follow a remount. An open journal must match
    // its identity and confirmed-prefix checksum; with no open part a
    // new journal may be created only when absence is confirmed.
    generation=sd.media_generation;
    if(!sd.accepting){state.message="SD unavailable";return;}
    if(queued&&part_open){
        if(!submit(Action::Recover,ambiguous_batch?inflight:0)){state.message="SD queue unavailable";return;}
    }else if(queued){
        // No part is open. A new journal is safe only if none exists.
        if(!submit(Action::Start)){state.message="SD queue unavailable";return;}
    }else if(!submit(Action::Finish)){state.message="SD unavailable";return;}
    failed=false;stopping=true;stop_since=millis();checkpoint=true;state.message="Recovering...";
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
        case Action::Start:part_open=true;part_written=0;part_hash=initial_hash;part_bytes=worker_header_bytes;part_suffix=worker_suffix;if(state.recording)state.message="Waiting for GPS";break;
        case Action::Batch:
            for(unsigned i=0;i<inflight;++i){part_hash=hash_line(part_hash,records[i].line);part_bytes+=std::strlen(records[i].line);}
            acknowledge(inflight);part_written+=inflight;inflight=0;
            if(!queued){checkpoint=false;last_checkpoint=now;}
            if(state.recording)state.message=state.paused?"Paused":"Recording";
            break;
        case Action::Recover:
            acknowledge(worker_recovered);inflight=0;ambiguous_batch=false;part_open=false;part_written=0;break;
        case Action::Rotate:part_open=false;part_written=0;break;
        case Action::Finish:saved();break;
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
        if(!state.paused&&(part_open||state.points)&&uint32_t(now-last_check)>=100){
            last_check=now;const auto f=gps_manager_fix();sampler.offer(f,now,time(nullptr));
            if(!f.navigation_ready(now)){state.speed_kmph=0;state.message="Waiting for GPS";}
            if(sampler.due(now,state.interval*1000)){
                if(queued==buffer_limit){state.message="RAM full - waiting for SD";sampler.split=true;}
                else{
                    const auto& c=sampler.candidate;maps::RoutePoint point;
                    if(maps::route_point(c.lat,c.lon,point)){
                        point.starts_segment=sampler.split;
                        const bool altitude=c.altitude_valid&&std::isfinite(c.altitude_m)&&std::fabs(c.altitude_m)<100000;
                        std::snprintf(records[queued].line,sizeof(Record::line),"%u,%.7f,%.7f,%u,%.2f,%lu,%u\n",
                            unsigned(point.starts_segment),c.lat,c.lon,unsigned(altitude),altitude?c.altitude_m:0.,
                            sampler.utc>=1577836800&&sampler.utc<4102444800LL?static_cast<unsigned long>(sampler.utc):0UL,unsigned(c.external));
                        ++queued;++state.points;live_publish(point);
                        if(previous&&!point.starts_segment)state.distance_m+=geo_distance_m(prev_lat,prev_lon,c.lat,c.lon);
                        prev_lat=c.lat;prev_lon=c.lon;previous=true;
                        state.speed_kmph=f.navigation_ready(now)&&c.speed_valid&&std::isfinite(c.speed_kmph)?c.speed_kmph:0;
                        sampler.recorded(now);state.message=c.external?"Recording (external GPS)":"Recording";
                    }
                }
            }
        }
    }
    service_storage(now);
}
