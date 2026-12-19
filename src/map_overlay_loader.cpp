#include "map_overlay_loader.h"
#include "map_scope.h"
#include "map_tile_loader.h"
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
uint32_t scene_serial=0;
void release_scene(OverlayScene* scene){
    if(scene)std::free(scene->choices);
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
    // Compact the existing scan in place before allocating the menu snapshot.
    unsigned count=0;
    for(unsigned i=0;i<catalog->count;++i){
        const auto& file=catalog->layers[i];
        if(file.issue!=FileIssue::None||file.kind==LayerKind::Unknown||(job.history&&file.kind!=LayerKind::GPX))continue;
        if(file.kind==LayerKind::Archive){
            const auto role=layer_rule(*rules,file.path).role;
            if(role!=SourceRole::VectorOverlay&&role!=SourceRole::RasterOverlay)continue;
        }
        catalog->layers[count++]=file;
    }
    catalog->count=count;
    if(!count){std::free(rules);std::free(catalog);return scan_continue();}
    if(!scan_continue()){std::free(rules);std::free(catalog);return false;}
    crash_stage(CrashLane::Storage,"Allocate overlay geometry");
    auto* memory=storage_allocate(sizeof(OverlayScene));
    if(!memory){std::free(rules);std::free(catalog);return false;}
    staging=new(memory) OverlayScene;staging->temporary=job.history;
    staging->truncated=catalog->truncated||catalog->missing;
    staging->choices=static_cast<OverlayFile*>(storage_allocate(count*sizeof(OverlayFile)));
    if(!staging->choices){std::free(rules);std::free(catalog);return false;}
    staging->choice_count=count;
    for(unsigned i=0;i<count;++i){
        const auto& file=catalog->layers[i];
        auto* choice=new(staging->choices+i) OverlayFile{};
        std::strcpy(choice->path,file.path);
        choice->enabled=job.history||layer_rule(*rules,file.path).enabled;
        choice->tiled=file.kind==LayerKind::Archive;
    }
    if(scanned){
        // Primary folder first; catalog order is stable inside each group.
        for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<catalog->count;++i){
            if(!scan_continue())goto finish;
            auto& l=catalog->layers[i];
            if(l.kind==LayerKind::Archive||l.primary!=(pass==0)||!staging->choices[i].enabled)continue;
            if(!data){data=static_cast<GpxData*>(storage_allocate(sizeof(GpxData)));if(!data){std::free(rules);std::free(catalog);return false;}new(data) GpxData;}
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
    std::free(data);std::free(rules);std::free(catalog);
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
bool save_overlay_visibility(uint32_t serial,const bool* enabled,unsigned count){
    const auto stats=storage_stats();
    if(!published||published->temporary||pending||!enabled||published->serial!=serial||published->choice_count!=count||
       !stats.accepting||stats.media_generation!=published->media)return false;
    struct Draft {Scope scope;LayerRules rules;};
    auto* mem=storage_allocate(sizeof(Draft));if(!mem)return false;
    auto* draft=new(mem) Draft{};
    bool success=load_map_settings(draft->scope,draft->rules);bool tiled_changed=false;
    // Remove default overrides first to leave space when swapping two choices.
    for(unsigned pass=0;success&&pass<2;++pass){
        for(unsigned i=0;i<count;++i){
            const auto& choice=published->choices[i];
            if(enabled[i]==choice.enabled||enabled[i]!=(pass==0))continue;
            auto rule=layer_rule(draft->rules,choice.path);
            rule.enabled=enabled[i];tiled_changed|=choice.tiled;
            if(!set_layer_rule(draft->rules,rule)){success=false;break;}
        }
    }
    if(success)success=save_map_settings(draft->scope,draft->rules);
    if(success&&tiled_changed)refresh_scope_index_rules(draft->scope,draft->rules);
    std::free(draft);return success;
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
    if(ready){release_scene(published);published=staging;if(published){published->serial=++scene_serial;published->media=generation;}}else release_scene(staging);
    staging=nullptr;return ready;
}
void overlay_cancel(){revision.fetch_add(1);release_scene(published);published=nullptr;overlay_poll();}
const OverlayScene* overlay_scene(){return published;}
}
