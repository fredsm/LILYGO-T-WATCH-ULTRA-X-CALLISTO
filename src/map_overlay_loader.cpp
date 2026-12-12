#include "map_overlay_loader.h"
#include "map_scope.h"
#include "storage_manager.h"
#include <SD.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
OverlayScene* published=nullptr;
OverlayScene* staging=nullptr;
std::atomic<uint32_t> revision{1};
std::atomic<bool> done{false};
bool pending=false,ok=false;
uint32_t submitted=0,generation=0;
struct Job{Scope scope;uint32_t revision;bool configured=false;};
bool work(const char*,const void* payload,size_t size){
    if(size!=sizeof(Job))return false;
    auto& job=*static_cast<const Job*>(payload);
    auto* catalog=static_cast<ScopedCatalog*>(storage_allocate(sizeof(ScopedCatalog)));
    auto* rules=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));
    GpxData* data=nullptr;
    if(!catalog||!rules){std::free(catalog);std::free(rules);return false;}
    new(catalog) ScopedCatalog{};new(rules) LayerRules{};
    bool scanned=false;{StorageAccess lease;if(lease){
        if(job.configured)scan_scope(job.scope,*catalog,false);
        else {Scope scope;clear_collections(scope);set_collection(scope,map_data_root,true);if(SD.exists(legacy_map_root))set_collection(scope,legacy_map_root,true);scan_scope(scope,*catalog,false);}
        scanned=true;
    }}
    bool has_overlay=false;for(unsigned i=0;i<catalog->count;++i)if(catalog->layers[i].kind!=LayerKind::Archive){has_overlay=true;break;}
    if(!has_overlay){staging->truncated=catalog->truncated||catalog->missing;std::free(rules);std::free(catalog);return scanned&&job.revision==revision.load();}
    data=static_cast<GpxData*>(storage_allocate(sizeof(GpxData)));if(!data){std::free(rules);std::free(catalog);return false;}new(data) GpxData{};
    load_layer_rules(*rules);
    if(scanned){
        staging->truncated=catalog->truncated||catalog->missing;
        // Primary folder first; catalog order is stable inside each group.
        for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<catalog->count;++i){
            if(job.revision!=revision.load())goto finish;
            auto& l=catalog->layers[i];
            if(l.kind==LayerKind::Archive||l.primary!=(pass==0)||!layer_rule(*rules,l.path).enabled)continue;
            unsigned remaining=overlay_point_budget-staging->count;
            if(!remaining){staging->truncated=true;continue;}
            data->points=staging->points+staging->count;data->capacity=remaining<route_point_limit?remaining:route_point_limit;
            auto status=load_overlay(l.path,*data);
            if(status!=GpxStatus::Ready){++staging->failed;if(status==GpxStatus::Limit)staging->truncated=true;continue;}
            if(data->line_count>overlay_line_budget-staging->line_count||data->waypoint_count>overlay_waypoint_budget-staging->waypoint_count){staging->truncated=true;continue;}
            for(unsigned j=0;j<data->line_count;++j){auto entry=data->lines[j];entry.first+=staging->count;staging->lines[staging->line_count++]=entry;}
            for(unsigned j=0;j<data->waypoint_count;++j)staging->waypoints[staging->waypoint_count++]=data->waypoints[j];
            staging->count+=data->count;++staging->files;
        }
    }
finish:
    std::free(data);std::free(rules);std::free(catalog);
    return scanned&&job.revision==revision.load();
}
void complete(bool success){ok=success;done.store(true,std::memory_order_release);}
}
bool overlay_pending(){return pending;}
bool overlay_request(uint32_t gen){
    if(pending)return false;
    auto* p=storage_allocate(sizeof(OverlayScene));if(!p)return false;
    staging=new(p) OverlayScene{};
    auto* mem=storage_allocate(sizeof(Job));if(!mem){std::free(staging);staging=nullptr;return false;}
    auto* job=new(mem) Job{};job->configured=load_scope(job->scope);job->revision=revision.load();
    submitted=job->revision;generation=gen;pending=true;done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/map",job,sizeof(Job),work,gen,complete)){pending=false;std::free(staging);staging=nullptr;return false;}
    return true;
}
bool overlay_poll(){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;bool ready=ok&&submitted==revision.load()&&generation==storage_stats().media_generation;
    if(ready){std::free(published);published=staging;}else std::free(staging);
    staging=nullptr;return ready;
}
void overlay_cancel(){revision.fetch_add(1);std::free(published);published=nullptr;overlay_poll();}
const OverlayScene* overlay_scene(){return published;}
}
