#include "diagnostic_log.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include "map_tile_loader.h"
#include "map_png_decoder.h"
#include "map_pmtiles_provider.h"
#include "map_catalog.h"
#include "map_spatial_index.h"
#include "map_vector_renderer.h"
#include "waypoint_groups.h"
#include "storage_manager.h"
#include <SD.h>
#include <Arduino.h>
#include <atomic>
#include <cstdlib>
#include <new>
#include <cstring>
#include <algorithm>
#include <initializer_list>
namespace maps {
namespace {
struct Request {TileKey key;uint32_t generation,epoch;char name[map_name_capacity]{};bool scoped=false;bool overlays_only=false,vector_basemap=false,allow_parent=false;TileKey next{-1,0,0};};
struct IndexJob {Scope scope;uint32_t generation,revision;bool configured=false;};
SpatialIndex* spatial=nullptr;
Scope* active_scope=nullptr;
std::atomic<uint32_t> scope_revision{1};
std::atomic<uint32_t> missing_revision{0};
std::atomic<uint32_t> missing_generation{0};
uint32_t index_revision=0,index_generation=0;
std::atomic<bool> index_done{false};
bool index_paused=false,release_index_requested=false;
bool index_pending=false,index_ok=false,index_ready=false,index_failed=false;
bool worker_scoped=false,published_scoped=false;
Metadata worker_metadata;
Metadata published_metadata;
uint32_t published_generation=0,published_revision=0;
bool root_xyz(const Scope& scope){
    if(!allowed_type(scope.basemap,2))return false;
    if(!std::strcmp(scope.primary,"/map"))return true;
    for(unsigned i=0;i<scope.count;++i)if(!std::strcmp(scope.additional[i],"/map"))return true;
    return false;
}
bool index_continue(){auto s=storage_stats();return index_revision==scope_revision.load()&&index_generation==s.media_generation&&s.media&&!s.usb_owned;}
bool index_work(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(IndexJob))return false;
    const auto& job=*static_cast<const IndexJob*>(payload);
    crash_mark(CrashLane::Storage,"tool:gps/map","Map index","Index start");
    index_generation=job.generation;index_revision=job.revision;worker_scoped=false;worker_metadata=Metadata{};
    StorageAccess lease;if(!lease||job.revision!=scope_revision.load())return false;
    // An unconfigured collection is empty, never an implicit recursive scan.
    if(!job.configured||!collection_count(job.scope))return true;
    // The storage manager initializes the directory tree on mount. A viewer
    // index is read-oriented; do not repeat FAT directory repair on open.
    // Missing catalog/cache directories are handled as unavailable data.
    crash_stage(CrashLane::Storage,"Allocate map index");
    if(!spatial){auto* p=storage_allocate(sizeof(SpatialIndex));if(!p)return false;spatial=new(p) SpatialIndex{};}
    if(!active_scope){auto* p=storage_allocate(sizeof(Scope));if(!p)return false;active_scope=new(p) Scope{};}
    auto* rules=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));if(!rules)return false;
    new(rules) LayerRules{};load_layer_rules(*rules);
    *active_scope=job.scope;
    // Track recordings and secure waypoint groups have independent loaders.
    // Do not enumerate recordings or touch the library cache for them.
    remove_collections_under(*active_scope,track_data_root);
    remove_collections_under(*active_scope,waypoint_group_root);
    remove_collections_under(*active_scope,car_history_root);
    crash_stage(CrashLane::Storage,"Build spatial index");
    const uint32_t started=millis();
    bool ok=build_spatial_index(*active_scope,*spatial,rules,index_continue);std::free(rules);
    ok=ok&&index_continue();
    if(ok)CALLISTO_LOG(ToolId::Map,Debug,MapIndex,millis()-started);
    if(ok){worker_metadata=spatial->metadata;worker_scoped=true;}
    return ok;
}
void index_complete(bool ok){index_ok=ok;index_done.store(true,std::memory_order_release);}
void collect_index(){
    if(!index_pending||!index_done.load(std::memory_order_acquire))return;
    index_pending=false;bool current=index_revision==scope_revision.load()&&index_generation==storage_stats().media_generation;
    index_ready=index_ok&&current;index_failed=!index_ok&&current;
    if(current){published_generation=index_generation;published_revision=index_revision;}
    if(index_ready){published_metadata=worker_metadata;published_scoped=worker_scoped;}
}

std::atomic<uint32_t> epoch{1};
std::atomic<bool> done{false};
bool pending=false;
uint32_t submitted_epoch=0;
bool submitted_scoped=false;
uint32_t submitted_revision=0;
std::atomic<uint32_t> cache_session{1};
uint32_t submitted_session=0;
TileKey submitted_key{};
char submitted_name[map_name_capacity]{};
TileResult result;
DirectoryCacheStats published_stats;
uint32_t render_ms=0,parents=0;
// Archive attribution is not fetched in the offline tile rendering path.
// Keep the explicit metadata reader available for source information.
TileStatus read_source(const Request& job,const SpatialPack& p,bool overlay){
    if(job.epoch!=epoch.load())return TileStatus::Cancelled;
    uint8_t* data=nullptr;size_t size=0;TileEncoding encoding=TileEncoding::PNG;TileStatus status;
    {
        StorageAccess lease;
        const bool pair=!overlay&&job.next.z==job.key.z&&intersects_tile(p,job.next);
        bool missing=false;
        status=lease?read_pmtiles_tile(job.key,data,size,&encoding,p.path,pair?&job.next:nullptr,&missing):TileStatus::Retry;
        if(missing&&job.epoch==epoch.load()&&index_generation==job.generation&&index_revision==scope_revision.load()){
            missing_generation.store(job.generation,std::memory_order_relaxed);
            if(missing_revision.exchange(index_revision,std::memory_order_release)!=index_revision)
                CALLISTO_LOG(ToolId::Map,Info,MapFileSkipped,0,uint8_t(FileIssue::Unavailable));
            std::free(data);return TileStatus::Missing;
        }
    }
    if(status==TileStatus::Ready){
        if(job.epoch!=epoch.load()){std::free(data);return TileStatus::Cancelled;}
        const uint32_t start=millis();
        if(!overlay)status=encoding==TileEncoding::MVT?render_vector(data,size,job.key.z,result.pixels):decode_png(data,size,result.pixels);
        else if(encoding==TileEncoding::MVT)status=composite_vector(data,size,job.key.z,result.pixels,p.opacity);
        else status=composite_png(data,size,result.pixels,p.opacity);
        render_ms+=millis()-start;
        if(!overlay&&status==TileStatus::Invalid)
            CALLISTO_LOG(ToolId::Map,Warning,MapDecodeFailed,millis()-start,job.key.z+1);
    }
    std::free(data);return status;
}
TileStatus scoped_tile(const Request& job){
    if(!spatial||!active_scope||index_generation!=job.generation||index_revision!=scope_revision.load())return TileStatus::Retry;
    unsigned candidates[scoped_limit];unsigned count=rank_candidates(*spatial,*active_scope,job.key,candidates,scoped_limit);
    bool invalid=false,retry=false,base=job.overlays_only&&result.pixels;int base_index=-1;
    for(unsigned i=0;!job.overlays_only&&i<count;++i){
        auto status=read_source(job,spatial->packs[candidates[i]],false);
        if(status==TileStatus::Cancelled)return status;
        invalid|=status==TileStatus::Invalid;
        if(status==TileStatus::Ready){base=true;base_index=int(candidates[i]);break;}retry|=status==TileStatus::Retry;
    }
    if(!base&&root_xyz(*active_scope)&&job.epoch==epoch.load()){
        uint8_t* data=nullptr;size_t size=0;TileStatus status;
        {StorageAccess lease;status=lease?legacy_png_provider().read_tile(job.key,data,size):TileStatus::Retry;
        if(lease&&status==TileStatus::Ready){auto m=legacy_png_provider().metadata();std::snprintf(result.attribution,sizeof(result.attribution),"%s",m.attribution);}}
        if(status==TileStatus::Ready)status=decode_png(data,size,result.pixels);
        std::free(data);base=status==TileStatus::Ready;retry|=status==TileStatus::Retry;
    }
    if(job.epoch!=epoch.load())return TileStatus::Cancelled;
    // An exact tile can exist but exceed a decoder or vector rendering limit.
    // Try lower detail only after exhausting exact bases, including other packs.
    // A retryable SD failure must never become a permanent low-detail tile.
    if(!base&&!retry&&!job.overlays_only&&job.allow_parent){
        Request parent=job;parent.next.z=-1;
        for(int level=1;level<=3&&level<=job.key.z&&!base&&!retry;++level){
            parent.key={job.key.z-level,job.key.x>>level,job.key.y>>level};
            unsigned n=rank_candidates(*spatial,*active_scope,parent.key,candidates,scoped_limit);
            for(unsigned i=0;i<n;++i){
                auto status=read_source(parent,spatial->packs[candidates[i]],false);
                if(status==TileStatus::Cancelled)return status;
                if(status==TileStatus::Retry){retry=true;break;}
                if(status==TileStatus::Invalid)invalid=true;
                if(status!=TileStatus::Ready)continue;
                expand_parent(result.pixels,job.key,level);
                const size_t used=std::strlen(result.attribution);
                std::snprintf(result.attribution+used,sizeof(result.attribution)-used,
                              "%sLower detail (z%d)",used?" | ":"",parent.key.z);
                ++parents;base=true;break;
            }
        }
        // Parent candidates replaced the exact list. Do not composite a parent twice.
        count=0;
    }
    // Hybrid automatically adds the best vector basemap over a raster base.
    if(base&&((job.overlays_only&&job.vector_basemap)||(!job.overlays_only&&active_scope->basemap==BasemapPreference::Hybrid&&(base_index<0||spatial->packs[base_index].tile_type==2)))){
        for(unsigned i=0;i<count;++i){auto p=spatial->packs[candidates[i]];if(p.tile_type!=1)continue;
            auto status=read_source(job,p,true);if(status==TileStatus::Cancelled)return status;if(status==TileStatus::Ready)break;retry|=status==TileStatus::Retry;}
    }
    // Bounded local compositor: one final RGB565 tile and at most one temporary
    // decoded tile. Raster overlays first, then vector features, order within role.
    constexpr unsigned layer_budget=8;unsigned rendered=0;
    for(auto role:{SourceRole::RasterOverlay,SourceRole::VectorOverlay}){
        unsigned ranked[scoped_limit];unsigned n=rank_candidates(*spatial,*active_scope,job.key,ranked,scoped_limit,role);
        // Stable order sort preserves priority order inside equal order.
        for(unsigned i=1;i<n;++i){unsigned v=ranked[i],j=i;while(j&&spatial->packs[ranked[j-1]].order>spatial->packs[v].order){ranked[j]=ranked[j-1];--j;}ranked[j]=v;}
        bool groups[5]{};
        for(unsigned i=0;i<n&&rendered<layer_budget;++i){
            const auto& p=spatial->packs[ranked[i]];
            if(p.group&&groups[p.group])continue;
            if(!base){result.pixels=static_cast<uint16_t*>(storage_allocate(tile_bytes));if(!result.pixels)return TileStatus::Retry;std::fill(result.pixels,result.pixels+tile_pixels,uint16_t(0));}
            auto status=read_source(job,p,true);
            if(status==TileStatus::Cancelled)return status;
            if(status==TileStatus::Ready){base=true;++rendered;if(p.group)groups[p.group]=true;}
            else if(!base){std::free(result.pixels);result.pixels=nullptr;}
            retry|=status==TileStatus::Retry;
        }
    }
    if(job.epoch!=epoch.load())return TileStatus::Cancelled;
    return base?TileStatus::Ready:retry?TileStatus::Retry:invalid?TileStatus::Invalid:TileStatus::Missing;
}
bool load(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(Request))return false;
    const auto& job=*static_cast<const Request*>(payload);
    if(job.epoch!=epoch.load(std::memory_order_acquire))return true;
    begin_pmtiles_cache(job.generation,submitted_session);
    if(!pmtiles_cache_stats().opens){render_ms=0;parents=0;}
    if(job.scoped){
        const auto before=pmtiles_cache_stats();
        const auto rendered=render_ms,fallbacks=parents;
        result.status=scoped_tile(job);
        const auto after=pmtiles_cache_stats();
        if(after.directory_ms!=before.directory_ms)CALLISTO_LOG(ToolId::Map,Debug,MapLookup,after.directory_ms-before.directory_ms);
        if(after.read_ms!=before.read_ms)CALLISTO_LOG(ToolId::Map,Debug,MapRead,after.read_ms-before.read_ms);
        if(after.inflate_ms!=before.inflate_ms)CALLISTO_LOG(ToolId::Map,Debug,MapInflate,after.inflate_ms-before.inflate_ms);
        if(render_ms!=rendered)CALLISTO_LOG(ToolId::Map,Debug,MapRender,render_ms-rendered);
        if(parents!=fallbacks)CALLISTO_LOG(ToolId::Map,Debug,MapParent,0,job.key.z+1);
        return true;
    }
    uint8_t* data=nullptr;size_t size=0;TileEncoding encoding=TileEncoding::PNG;
    {
        StorageAccess lease;
        bool legacy=false;
        result.status=lease?read_offline_tile(job.key,data,size,&encoding,job.name,&legacy):TileStatus::Retry;
        if(legacy&&result.status==TileStatus::Ready){auto m=legacy_png_provider().metadata();std::snprintf(result.attribution,sizeof(result.attribution),"%s",m.attribution);}
    }
    if(result.status==TileStatus::Ready){
        if(job.epoch==epoch.load(std::memory_order_acquire))
            result.status=encoding==TileEncoding::MVT?render_vector(data,size,job.key.z,result.pixels):decode_png(data,size,result.pixels);
        else result.status=TileStatus::Cancelled;
    }
    std::free(data);
    // A valid archive index can still reference malformed image/geometry.
    // Recover using the legacy tile, but never retry a cancelled request.
    if(result.status==TileStatus::Invalid&&job.epoch==epoch.load(std::memory_order_acquire)){
        data=nullptr;size=0;
        {
            StorageAccess lease;
            result.status=lease?legacy_png_provider().read_tile(job.key,data,size):TileStatus::Retry;
            if(result.status==TileStatus::Ready){auto m=legacy_png_provider().metadata();std::snprintf(result.attribution,sizeof(result.attribution),"%s",m.attribution);}
        }
        if(result.status==TileStatus::Ready)
            result.status=job.epoch==epoch.load(std::memory_order_acquire)?decode_png(data,size,result.pixels):TileStatus::Cancelled;
        std::free(data);
    }
    return true; // missing/invalid tiles are not SD transport failures
}
uint32_t tile_started;
void complete(bool ok){
    if(ok && result.status==TileStatus::Invalid) CALLISTO_LOG(ToolId::Map, Warning, InvalidTile, millis()-tile_started,result.key.z+1);
    else if(ok && result.status==TileStatus::Missing) CALLISTO_LOG(ToolId::Map, Debug, MapTileMissing, millis()-tile_started,result.key.z+1);
    else if(ok && result.status==TileStatus::Retry) CALLISTO_LOG(ToolId::Map, Debug, MapTileRetry, millis()-tile_started,result.key.z+1);
    else if(ok && result.status==TileStatus::Ready) CALLISTO_LOG(ToolId::Map, Debug, Tile, millis()-tile_started);
    if(!ok)result.status=TileStatus::Cancelled;
    if(submitted_session!=cache_session.load(std::memory_order_acquire)){clear_pmtiles_cache();}
    done.store(true,std::memory_order_release);
}
}
DirectoryCacheStats last_tile_stats(){return published_stats;}
static bool request_impl(TileKey key,uint32_t generation,uint16_t* base,bool vector_basemap,const TileKey* next=nullptr,bool allow_parent=false){
    if(pending)return false;
    collect_index();
    // The active scope is loaded during metadata discovery; avoid NVS reads per tile.
    const bool scoped=index_ready&&published_scoped&&published_revision==scope_revision.load()&&published_generation==generation;
    if(base&&!scoped)return false;
    // A published empty selection must not fall back to legacy archive reads.
    if(index_ready&&!published_scoped&&published_generation==generation&&published_revision==scope_revision.load())return false;
    Scope scope;if(!scoped&&load_scope(scope))return false;
    if(scoped&&(!index_ready||published_generation!=generation||published_revision!=scope_revision.load()))return false;
    auto* job=static_cast<Request*>(storage_allocate(sizeof(Request)));
    if(!job)return false;
    submitted_epoch=epoch.load(std::memory_order_relaxed);
    submitted_key=key;submitted_session=cache_session.load();submitted_scoped=scoped;submitted_revision=scope_revision.load();
    new(job) Request{key,generation,submitted_epoch};job->scoped=scoped;job->overlays_only=base!=nullptr;job->vector_basemap=vector_basemap;
    job->allow_parent=allow_parent;if(next)job->next=*next;
    if(!scoped){
        selected_map(job->name,sizeof(job->name));
        std::memcpy(submitted_name,job->name,sizeof(submitted_name));
    }
    result=TileResult{};result.key=key;result.generation=generation;result.pixels=base;
    pending=true;done.store(false,std::memory_order_relaxed);
    tile_started=millis();
    if(!storage_submit_owned_completion("/map",job,sizeof(Request),load,generation,complete,StoragePriority::Interactive)){
        CALLISTO_LOG(ToolId::Map, Warning, TileRejected);
        pending=false;result.pixels=nullptr;return false;
    }
    return true;
}
bool request_tile(TileKey key,uint32_t generation,const TileKey* next,bool allow_parent){return request_impl(key,generation,nullptr,false,next,allow_parent);}
bool request_local_overlays(TileKey key,uint32_t generation,uint16_t* base,bool vector_basemap){return base&&request_impl(key,generation,base,vector_basemap);}
bool poll_tile(TileResult& out){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;
    char active[map_name_capacity]{};if(!submitted_scoped)selected_map(active,sizeof(active));
    if(submitted_epoch!=epoch.load(std::memory_order_relaxed)||(submitted_scoped?submitted_revision!=scope_revision.load():std::strcmp(active,submitted_name)!=0)){
        std::free(result.pixels);result=TileResult{};if(submitted_session!=cache_session.load()||!submitted_scoped)clear_pmtiles_cache();return false;
    }
    published_stats=pmtiles_cache_stats();
    published_stats.render_ms=render_ms;published_stats.parents=parents;
    out=result;result=TileResult{};return true;
}
bool tile_pending(){
    if(pending&&submitted_epoch!=epoch.load()&&done.load(std::memory_order_acquire)){TileResult discard;if(poll_tile(discard))std::free(discard.pixels);}
    return pending;
}
bool pending_tile_key(TileKey& key){
    if(!pending||submitted_epoch!=epoch.load(std::memory_order_relaxed))return false;
    key=submitted_key;return true;
}
void cancel_tiles(){
    cache_session.fetch_add(1,std::memory_order_acq_rel);
    epoch.fetch_add(1,std::memory_order_acq_rel);
    TileResult discard;
    if(poll_tile(discard))std::free(discard.pixels);
    if(!pending){clear_pmtiles_cache();}
}
void supersede_tile(){
    epoch.fetch_add(1,std::memory_order_acq_rel);
    TileResult discard;if(poll_tile(discard))std::free(discard.pixels);
}
bool request_scope_index(uint32_t generation){
    scope_index_maintenance();collect_index();
    if(!recovery_operation_allowed(RecoveryOperation::MapIndex)||index_paused||index_pending||pending||release_index_requested)return false;
    if(index_ready&&published_generation==generation&&published_revision==scope_revision.load())return true;
    if(index_failed&&published_generation==generation&&published_revision==scope_revision.load())return false;
    auto* job=static_cast<IndexJob*>(storage_allocate(sizeof(IndexJob)));if(!job)return false;
    new(job) IndexJob{};job->configured=load_scope(job->scope);job->generation=generation;job->revision=scope_revision.load();
    index_pending=true;index_ready=false;index_failed=false;index_done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/map",job,sizeof(IndexJob),index_work,generation,index_complete,StoragePriority::Background)){index_pending=false;return false;}
    return true;
}
bool scope_index_metadata(Metadata& out,uint32_t generation){
    collect_index();if(!index_ready||published_generation!=generation||published_revision!=scope_revision.load())return false;
    out=published_metadata;return true;
}
bool scope_index_zoom_at(map_geometry::Coordinate point,uint32_t generation,uint32_t& mask){
    collect_index();
    if(index_pending||!index_ready||!published_scoped||!spatial||published_generation!=generation||published_revision!=scope_revision.load())return false;
    mask=location_zoom_mask(*spatial,point);return true;
}
bool scope_region_name(double lat,double lon,uint32_t generation,char* out,size_t capacity){
    if(!out||!capacity)return false;out[0]=0;collect_index();
    if(index_pending||!index_ready||!published_scoped||!spatial||published_generation!=generation||published_revision!=scope_revision.load())return false;
    const SpatialPack* best=nullptr;for(unsigned i=0;i<spatial->count;++i){if(!pack_eligible(*spatial,i))continue;const auto& p=spatial->packs[i];if(!p.bounded||lat<p.south||lat>p.north)continue;bool inside=p.west<=p.east?(lon>=p.west&&lon<=p.east):(lon>=p.west||lon<=p.east);if(inside&&(!best||p.area<best->area))best=&p;}
    if(!best)return false;const char* base=std::strrchr(best->path,'/');base=base?base+1:best->path;size_t n=std::strlen(base);if(n>8&&!std::strcmp(base+n-8,".pmtiles"))n-=8;n=n<capacity-1?n:capacity-1;std::memcpy(out,base,n);out[n]=0;return n>0;
}

bool scope_index_pending(){collect_index();return index_pending;}
bool scope_index_failed(uint32_t generation){collect_index();return index_failed&&published_generation==generation&&published_revision==scope_revision.load();}
bool scope_index_paused(){return index_paused;}
void stop_scope_index(){index_paused=true;release_scope_index();}
void resume_scope_index(){index_paused=false;}
bool consume_missing_scope_source(){
    const auto revision=missing_revision.exchange(0,std::memory_order_acq_rel);
    return revision&&revision==scope_revision.load()&&missing_generation.load()==storage_stats().media_generation;
}
void invalidate_scope_index(){
    scope_revision.fetch_add(1,std::memory_order_acq_rel);index_ready=false;index_failed=false;cancel_tiles();
}
void refresh_scope_index_rules(const Scope& scope,const LayerRules& rules){
    collect_index();cancel_tiles();
    if(index_pending||tile_pending()||!index_ready||!published_scoped||!spatial||!active_scope||
        release_index_requested||published_generation!=storage_stats().media_generation||published_revision!=scope_revision.load()){
        invalidate_scope_index();return;
    }
    unsigned count=0;
    for(unsigned i=0;i<collection_count(scope);++i){
        const char* path=collection_path(scope,i);
        if(in_folder(path,track_data_root)||in_folder(path,waypoint_group_root)||in_folder(path,car_history_root))continue;
        const char* previous=collection_path(*active_scope,count++);
        if(!previous||std::strcmp(previous,path)){invalidate_scope_index();return;}
    }
    if(count!=collection_count(*active_scope)){invalidate_scope_index();return;}
    active_scope->basemap=scope.basemap;active_scope->overlap=scope.overlap;
    apply_spatial_rules(*spatial,*active_scope,&rules);
    published_metadata=worker_metadata=spatial->metadata;
}
void release_scope_index(){
    if(!release_index_requested){release_index_requested=true;invalidate_scope_index();}
    scope_index_maintenance();
}
void scope_index_maintenance(){
    if(!release_index_requested)return;
    collect_index();
    // Neither pointer may be freed while an admitted index/tile job still
    // has access. The completion release/acquire handshake precedes this.
    if(index_pending||tile_pending())return;
    std::free(spatial);spatial=nullptr;std::free(active_scope);active_scope=nullptr;
    index_ready=index_failed=published_scoped=worker_scoped=false;
    release_index_requested=false;
}
}
