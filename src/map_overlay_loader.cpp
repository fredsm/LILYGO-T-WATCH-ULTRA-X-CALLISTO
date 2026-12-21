#include "map_overlay_loader.h"
#include "map_scope.h"
#include "storage_manager.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include "diagnostic_log.h"
#include <SD.h>
#include <Preferences.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
OverlayScene* published=nullptr;
OverlayScene* staging=nullptr;
void release_scene(OverlayScene* scene){
    if(scene)for(unsigned i=0;i<scene->line_count;++i)track_geometry_release(scene->tracks[i]);
    std::free(scene);
}
void prepare_track(TrackGeometry& g,const RoutePoint* points,const uint32_t* utc,unsigned count,unsigned quota,uint16_t source){
    if(!g.points&&count&&quota){
        const unsigned cap=std::min(count,quota);g.points=static_cast<sampling::Point*>(storage_allocate(size_t(cap)*sizeof(sampling::Point)));
        if(g.points){g.capacity=cap;for(unsigned i=0;i<cap;++i)new(g.points+i) sampling::Point{};sampling::Sampler<> sampler(g.points,cap,{},60);
            for(unsigned i=0;i<count;++i){const auto p=route_coordinate(points[i]);sampling::Point item;if(!sampling::make(item,p.lat,p.lon,utc?utc[i]:0,source,sampling::Kind::Track,points[i].starts_segment)){track_geometry_release(g);return;}g.timing.observe(item.utc);if(!sampler.push(item)){track_geometry_release(g);return;}}
            g.count=sampler.finish();g.original_count=count;}
    }
    if(!g.points)return;
    unsigned blocks=(g.count+track_render_block-1)/track_render_block;
    g.bounds=static_cast<TrackBounds*>(storage_allocate(size_t(blocks)*sizeof(TrackBounds)));
    if(g.bounds)for(unsigned i=0;i<blocks;++i)g.bounds[i]=track_bounds(g.points,g.count,i);
}
std::atomic<uint32_t> revision{1};
std::atomic<bool> done{false};
bool pending=false,ok=false;
bool recovery_loaded=false,recovery_paused=false;
uint32_t submitted=0,generation=0;
uint32_t scene_revision=0;
struct Job{Scope scope;uint32_t revision,media;bool history=false,sample_saved=true;};
struct SamplePlan {sampling::Demand demand[scoped_limit]{};unsigned quota[scoped_limit]{};};
uint32_t worker_revision=0,worker_media=0;
bool scan_continue(){const auto sd=storage_stats();return revision.load()==worker_revision&&sd.accepting&&sd.media_generation==worker_media;}
bool work(const char*,const void* payload,size_t size){
    if(size!=sizeof(Job))return false;
    auto& job=*static_cast<const Job*>(payload);
    worker_revision=job.revision;worker_media=job.media;
    if(!scan_continue())return false;
    crash_mark(CrashLane::Storage,"tool:gps/map","Map overlays","Allocate overlay catalog");
    auto* catalog=static_cast<ScopedCatalog*>(storage_allocate(sizeof(ScopedCatalog)));
    GpxData* data=nullptr;
    if(!catalog)return false;new(catalog) ScopedCatalog;
    crash_stage(CrashLane::Storage,"Enumerate overlay folders");
    bool scanned=false;{StorageAccess lease;if(lease){
        scan_scope(job.scope,*catalog,false,scan_continue);
        // Missing/removed collections may return a partial or empty catalog.
        scanned=true;
    }}
    if(!scanned||!scan_continue()){std::free(catalog);return false;}
    if(!catalog->count){std::free(catalog);return true;}
    crash_stage(CrashLane::Storage,"Load overlay layer settings");
    auto* rules=job.history?nullptr:static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));
    if(!job.history&&!rules){std::free(catalog);return false;}if(rules){new(rules) LayerRules;load_layer_rules(*rules);}
    crash_stage(CrashLane::Storage,"Filter overlay catalog");
    // Only enabled geometry belongs to this scene. Tile overlays are owned
    // by the tile loader, and file selection by Map Collections.
    unsigned count=0;
    for(unsigned i=0;i<catalog->count;++i){
        const auto& file=catalog->layers[i];
        if(file.issue!=FileIssue::None||file.kind==LayerKind::Unknown||file.kind==LayerKind::Archive||(job.history&&file.kind!=LayerKind::GPX&&file.kind!=LayerKind::NativeTrack))continue;
        if(rules&&!layer_rule(*rules,file.path).enabled)continue;
        catalog->layers[count++]=file;
    }
    catalog->count=count;
    std::free(rules); // rules are no longer needed once the catalog is filtered
    if(!count){std::free(catalog);return scan_continue();}
    if(!scan_continue()){std::free(catalog);return false;}
    crash_stage(CrashLane::Storage,"Allocate overlay geometry");
    auto* memory=storage_allocate(sizeof(OverlayScene));
    if(!memory){std::free(catalog);return false;}
    staging=new(memory) OverlayScene;staging->temporary=job.history;
    staging->truncated=catalog->truncated||catalog->missing;
    unsigned track_budget=job.sample_saved?track_render_budget:0;
    auto* plan_memory=track_budget?storage_allocate(sizeof(SamplePlan)):nullptr;
    auto* plan=plan_memory?new(plan_memory) SamplePlan{}:nullptr;
    if(track_budget&&!plan){staging->truncated=true;track_budget=0;}
    if(plan){StorageAccess access;if(!access){std::free(plan);std::free(catalog);return false;}
        // Estimate demand using only file metadata. Actual records are read
        // once below; unused quotas are redistributed to later files.
        for(unsigned i=0;i<count&&scan_continue();++i){const auto& l=catalog->layers[i];if(l.kind!=LayerKind::NativeTrack&&l.kind!=LayerKind::GPX)continue;
            auto file=SD.open(l.path,FILE_READ);if(!file)continue;const size_t size=file.size();file.close();
            const size_t estimate=l.kind==LayerKind::NativeTrack?(size>track_format::header_bytes?(size-track_format::header_bytes)/sizeof(track_format::Record):0):size/20;
            plan->demand[i].count=unsigned(std::min<size_t>(track_format::file_point_limit,std::max<size_t>(2,estimate)));
        }}
    if(scanned){
        // Primary folder first; catalog order is stable inside each group.
        for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<catalog->count;++i){
            if(!scan_continue())goto finish;
            auto& l=catalog->layers[i];
            if(l.primary!=(pass==0))continue;
            if(!data){data=static_cast<GpxData*>(storage_allocate(sizeof(GpxData)));if(!data){std::free(plan);std::free(catalog);return false;}new(data) GpxData;}
            unsigned remaining=overlay_point_budget-staging->count;
            if(!remaining){staging->truncated=true;continue;}
            data->points=staging->points+staging->count;data->capacity=remaining<route_point_limit?remaining:route_point_limit;
            // Native recordings sample independently
            // of their route overview; leave scene geometry for other files.
            if(l.kind==LayerKind::NativeTrack&&count>1)data->capacity=std::min(data->capacity,std::max(2u,overlay_point_budget/count));
            unsigned quota=0;if(plan){sampling::quotas(plan->demand,count,track_budget,plan->quota);quota=plan->quota[i];plan->demand[i].count=0;}
            if(quota&&l.kind==LayerKind::GPX){data->utc=static_cast<uint32_t*>(storage_allocate(data->capacity*sizeof(uint32_t)));if(!data->utc)staging->truncated=true;}
            crash_stage(CrashLane::Storage,"Load overlay geometry");
            TrackGeometry detail;
            auto status=l.kind==LayerKind::NativeTrack?load_native_track(l.path,*data,&detail,quota,scan_continue,uint16_t(staging->line_count)):load_overlay(l.path,*data);
            if(status!=GpxStatus::Ready){std::free(data->utc);data->utc=nullptr;track_geometry_release(detail);CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(status==GpxStatus::Unavailable?FileIssue::Unavailable:status==GpxStatus::Limit?FileIssue::Unsupported:FileIssue::InvalidData));++staging->failed;if(status==GpxStatus::Limit)staging->truncated=true;continue;}
            if(job.history){bool recorded=data->line_count!=0;for(unsigned j=0;j<data->line_count;++j)recorded&=data->lines[j].recorded;
                if(!recorded){std::free(data->utc);data->utc=nullptr;track_geometry_release(detail);CALLISTO_LOG(ToolId::Map,Info,MapFileSkipped,0,uint8_t(FileIssue::WrongLocation));++staging->failed;continue;}}
            if(data->line_count>overlay_line_budget-staging->line_count||data->waypoint_count>overlay_waypoint_budget-staging->waypoint_count){std::free(data->utc);data->utc=nullptr;track_geometry_release(detail);staging->truncated=true;continue;}
            sampling::Demand line_demands[gpx_route_limit]{};unsigned line_quota[gpx_route_limit]{};
            for(unsigned j=0;j<data->line_count;++j)if(data->lines[j].recorded)line_demands[j].count=data->lines[j].count;
            sampling::quotas(line_demands,data->line_count,quota,line_quota);
            // Multiple recorded GPX tracks in the same selected file share a
            // wall-clock span. Separate files, not parser lines, define breaks.
            TrackTiming gpx_timing;
            if(l.kind==LayerKind::GPX&&data->utc)for(unsigned j=0;j<data->line_count;++j)if(data->lines[j].recorded)
                for(unsigned k=0;k<data->lines[j].count;++k)gpx_timing.observe(data->utc[data->lines[j].first+k]);
            for(unsigned j=0;j<data->line_count;++j){auto entry=data->lines[j];entry.first+=staging->count;unsigned index=staging->line_count++;staging->lines[index]=entry;
                if(entry.recorded){auto& g=staging->tracks[index];if(j==0){g=detail;detail={};}
                    if(l.kind!=LayerKind::NativeTrack){prepare_track(g,staging->points+entry.first,data->utc?data->utc+data->lines[j].first:nullptr,entry.count,line_quota[j],uint16_t(index));if(g.points&&gpx_timing.first){g.timing.first=gpx_timing.first;g.timing.last=gpx_timing.last;}}
                    else prepare_track(g,nullptr,nullptr,0,0,uint16_t(index)); // build bounds for streamed samples
                    track_budget-=g.capacity;
                    if(job.sample_saved&&!g.points)staging->truncated=true;
                    if(g.points&&g.count<g.original_count)staging->sampled=true;
                    if(g.points)for(unsigned k=0;k<g.count;++k)staging->track_bounds.add(g.points[k].world());
                    else for(unsigned k=0;k<entry.count;++k)staging->track_bounds.add(map_geometry::project(route_coordinate(staging->points[entry.first+k]),0));
                }}
            std::free(data->utc);data->utc=nullptr;
            track_geometry_release(detail);
            for(unsigned j=0;j<data->waypoint_count;++j)staging->waypoints[staging->waypoint_count++]=data->waypoints[j];
            staging->count+=data->count;++staging->files;
        }
    }
finish:
    std::free(plan);std::free(data);std::free(catalog);
    return scanned&&scan_continue();
}
void complete(bool success){ok=success;done.store(true,std::memory_order_release);}
}
bool overlay_pending(){return pending;}
bool overlay_recovery_paused(){
    if(!recovery_loaded){Preferences p;if(p.begin("map-recovery",true)){recovery_paused=p.getBool("overlay-pause",false);p.end();}recovery_loaded=true;}
    return recovery_paused;
}
bool overlay_set_recovery_paused(bool paused){
    Preferences p;if(!p.begin("map-recovery",false))return false;
    bool saved=p.putBool("overlay-pause",paused)>0;p.end();if(!saved)return false;
    recovery_loaded=true;recovery_paused=paused;overlay_cancel();return true;
}
bool overlay_request(uint32_t gen,const Scope* history_selection,bool sample_saved){
    if(!recovery_operation_allowed(RecoveryOperation::MapOverlays)||pending||overlay_recovery_paused())return false;
    auto* mem=storage_allocate(sizeof(Job));if(!mem)return false;
    auto* job=new(mem) Job;job->history=history_selection!=nullptr;job->sample_saved=job->history||sample_saved;if(history_selection)job->scope=*history_selection;
    if((!history_selection&&!load_scope(job->scope))||!collection_count(job->scope)){std::free(job);return false;}
    job->revision=revision.load();job->media=gen;
    submitted=job->revision;generation=gen;pending=true;done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/map",job,sizeof(Job),work,gen,complete)){pending=false;release_scene(staging);staging=nullptr;return false;}
    return true;
}
bool overlay_poll(){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;bool ready=ok&&submitted==revision.load()&&generation==storage_stats().media_generation;
    if(ready){release_scene(published);published=staging;++scene_revision;}else release_scene(staging);
    staging=nullptr;return ready;
}
void overlay_cancel(){revision.fetch_add(1);release_scene(published);published=nullptr;++scene_revision;overlay_poll();}
void overlay_drop_track_samples(){if(!published)return;for(unsigned i=0;i<published->line_count;++i)track_geometry_release(published->tracks[i]);published->sampled=false;++scene_revision;}
const OverlayScene* overlay_scene(){return published;}
uint32_t overlay_scene_revision(){return scene_revision;}
}
