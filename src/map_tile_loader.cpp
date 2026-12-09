#include "map_tile_loader.h"
#include "map_png_decoder.h"
#include "map_pmtiles_provider.h"
#include "map_catalog.h"
#include "map_vector_renderer.h"
#include "storage_manager.h"
#include <atomic>
#include <cstdlib>
#include <new>
#include <cstring>
namespace maps {
namespace {
struct Request {TileKey key;uint32_t generation,epoch;char name[map_name_capacity]{};};
std::atomic<uint32_t> epoch{1};
std::atomic<bool> done{false};
bool pending=false;
uint32_t submitted_epoch=0;
TileKey submitted_key{};
char submitted_name[map_name_capacity]{};
TileResult result;
uint32_t credit_generation=0,credit_epoch=0;
bool credit_valid=false;
char credit[384]{};
char credit_name[map_name_capacity]{};
bool load(const char*,const void* payload,size_t bytes){
    if(bytes!=sizeof(Request))return false;
    const auto& job=*static_cast<const Request*>(payload);
    if(job.epoch!=epoch.load(std::memory_order_acquire))return true;
    begin_pmtiles_cache(job.generation,job.epoch);
    uint8_t* data=nullptr;size_t size=0;TileEncoding encoding=TileEncoding::PNG;
    {
        StorageAccess lease;
        result.status=lease?read_offline_tile(job.key,data,size,&encoding,job.name):TileStatus::Retry;
        if(lease&&(!credit_valid||credit_generation!=job.generation||credit_epoch!=job.epoch||std::strcmp(credit_name,job.name))){
            read_map_attribution(credit,sizeof(credit),job.name);std::memcpy(credit_name,job.name,sizeof(credit_name));credit_generation=job.generation;credit_epoch=job.epoch;credit_valid=true;
        }
        if(lease)std::memcpy(result.attribution,credit,sizeof(credit));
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
        }
        if(result.status==TileStatus::Ready)
            result.status=job.epoch==epoch.load(std::memory_order_acquire)?decode_png(data,size,result.pixels):TileStatus::Cancelled;
        std::free(data);
    }
    return true; // missing/invalid tiles are not SD transport failures
}
void complete(bool ok){
    if(!ok)result.status=TileStatus::Cancelled;
    if(submitted_epoch!=epoch.load(std::memory_order_acquire))clear_pmtiles_cache();
    done.store(true,std::memory_order_release);
}
}
bool request_tile(TileKey key,uint32_t generation){
    if(pending)return false;
    auto* job=static_cast<Request*>(storage_allocate(sizeof(Request)));
    if(!job)return false;
    submitted_epoch=epoch.load(std::memory_order_relaxed);
    submitted_key=key;
    new(job) Request{key,generation,submitted_epoch};
    selected_map(job->name,sizeof(job->name));std::memcpy(submitted_name,job->name,sizeof(submitted_name));
    result=TileResult{};result.key=key;result.generation=generation;
    pending=true;done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/map",job,sizeof(Request),load,generation,complete)){
        pending=false;return false;
    }
    return true;
}
bool poll_tile(TileResult& out){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;
    char active[map_name_capacity];selected_map(active,sizeof(active));
    if(submitted_epoch!=epoch.load(std::memory_order_relaxed)||std::strcmp(active,submitted_name)){
        std::free(result.pixels);result=TileResult{};clear_pmtiles_cache();return false;
    }
    out=result;result=TileResult{};return true;
}
bool tile_pending(){return pending;}
bool pending_tile_key(TileKey& key){
    if(!pending||submitted_epoch!=epoch.load(std::memory_order_relaxed))return false;
    key=submitted_key;return true;
}
void cancel_tiles(){
    epoch.fetch_add(1,std::memory_order_acq_rel);
    TileResult discard;
    if(poll_tile(discard))std::free(discard.pixels);
    if(!pending)clear_pmtiles_cache();
}
}
