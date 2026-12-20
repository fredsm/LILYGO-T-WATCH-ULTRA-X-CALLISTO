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
    std::free(scene);
}
std::atomic<uint32_t> revision{1};
std::atomic<bool> done{false};
bool pending=false,ok=false;
bool recovery_loaded=false,recovery_paused=false;
uint32_t submitted=0,generation=0;
struct Job{Scope scope;uint32_t revision,media;bool history=false;};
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
        if(file.issue!=FileIssue::None||file.kind==LayerKind::Unknown||file.kind==LayerKind::Archive||(job.history&&file.kind!=LayerKind::GPX))continue;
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
    if(scanned){
        // Primary folder first; catalog order is stable inside each group.
        for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<catalog->count;++i){
            if(!scan_continue())goto finish;
            auto& l=catalog->layers[i];
            if(l.primary!=(pass==0))continue;
            if(!data){data=static_cast<GpxData*>(storage_allocate(sizeof(GpxData)));if(!data){std::free(catalog);return false;}new(data) GpxData;}
            unsigned remaining=overlay_point_budget-staging->count;
            if(!remaining){staging->truncated=true;continue;}
            data->points=staging->points+staging->count;data->capacity=remaining<route_point_limit?remaining:route_point_limit;
            crash_stage(CrashLane::Storage,"Load overlay geometry");
            auto status=load_overlay(l.path,*data);
            if(status!=GpxStatus::Ready){CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(status==GpxStatus::Unavailable?FileIssue::Unavailable:status==GpxStatus::Limit?FileIssue::Unsupported:FileIssue::InvalidData));++staging->failed;if(status==GpxStatus::Limit)staging->truncated=true;continue;}
            if(job.history){bool recorded=data->line_count!=0;for(unsigned j=0;j<data->line_count;++j)recorded&=data->lines[j].recorded;
                if(!recorded){CALLISTO_LOG(ToolId::Map,Info,MapFileSkipped,0,uint8_t(FileIssue::WrongLocation));++staging->failed;continue;}}
            if(data->line_count>overlay_line_budget-staging->line_count||data->waypoint_count>overlay_waypoint_budget-staging->waypoint_count){staging->truncated=true;continue;}
            for(unsigned j=0;j<data->line_count;++j){auto entry=data->lines[j];entry.first+=staging->count;staging->lines[staging->line_count++]=entry;}
            for(unsigned j=0;j<data->waypoint_count;++j)staging->waypoints[staging->waypoint_count++]=data->waypoints[j];
            staging->count+=data->count;++staging->files;
        }
    }
finish:
    std::free(data);std::free(catalog);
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
bool overlay_request(uint32_t gen,const Scope* history_selection){
    if(!recovery_operation_allowed(RecoveryOperation::MapOverlays)||pending||overlay_recovery_paused())return false;
    auto* mem=storage_allocate(sizeof(Job));if(!mem)return false;
    auto* job=new(mem) Job;job->history=history_selection!=nullptr;if(history_selection)job->scope=*history_selection;
    if((!history_selection&&!load_scope(job->scope))||!collection_count(job->scope)){std::free(job);return false;}
    job->revision=revision.load();job->media=gen;
    submitted=job->revision;generation=gen;pending=true;done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/map",job,sizeof(Job),work,gen,complete)){pending=false;release_scene(staging);staging=nullptr;return false;}
    return true;
}
bool overlay_poll(){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;bool ready=ok&&submitted==revision.load()&&generation==storage_stats().media_generation;
    if(ready){release_scene(published);published=staging;}else release_scene(staging);
    staging=nullptr;return ready;
}
void overlay_cancel(){revision.fetch_add(1);release_scene(published);published=nullptr;overlay_poll();}
const OverlayScene* overlay_scene(){return published;}
}
