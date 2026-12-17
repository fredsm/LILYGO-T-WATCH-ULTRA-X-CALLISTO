#include "map_source_loader.h"
#include "map_online_worker.h"
#include "map_online_cache.h"
#include "map_png_decoder.h"
#include "map_vector_renderer.h"
#include <algorithm>
#include <atomic>
#include "network_access.h"
#include "radio_manager.h"
#include "storage_manager.h"
#include <Arduino.h>
#include <cstdlib>
#include <cstring>
#include <new>
#include <initializer_list>
namespace maps {
namespace {
OnlineConfig* config=nullptr;
OnlineConfig* providers=nullptr;
unsigned provider_slot=0,provider_cursor=0;
unsigned provider_order[online_provider_count]{0,1};bool vector_allowed=true;
bool hybrid=false,composing=false,local_composing=false,base_remote=false;
unsigned base_slot=online_provider_count,overlay_cursor=0,overlay_order[online_provider_count]{0,1};
TileResult composed;
bool raster=true,active=false,local_available=false,remote_available=false,cancelled=false;
bool provider_allowed(const OnlineConfig& c){return online_source_allowed(c,raster,vector_allowed);}
TileSource current=TileSource::None;
TileKey key{};
TileKey visible_next{-1,0,0};
uint32_t generation=0,revision=1,network_retry_at[online_provider_count]{};
TileStatus previous=TileStatus::Missing;
bool cache_pending=false,cache_tried=false,online_tried=false,offline_tried=false,parent_tried=false;
std::atomic<bool> cache_done{false};
TileResult cache_result;
struct CacheRead {OnlineConfig config;TileKey key;uint32_t generation;uint16_t* base;};
struct CacheWrite {OnlineConfig config;TileKey key;size_t bytes;uint32_t ttl,stored;};
bool read_cache(const char*,const void* payload,size_t size){
    if(size!=sizeof(CacheRead))return false;
    const auto& job=*static_cast<const CacheRead*>(payload);StorageAccess lease;
    if(!lease)return false;
    uint8_t* bytes=nullptr;size_t count=0;
    cache_result.status=online_cache_read(job.config,job.key,bytes,count);
    if(cache_result.status==TileStatus::Ready){
        if(job.base){
            if(job.config.type==OnlineType::MVT){uint8_t* raw=nullptr;size_t n=0;const uint8_t* data=bytes;size_t len=count;if(count>=2&&bytes[0]==0x1f&&bytes[1]==0x8b){cache_result.status=inflate_gzip(bytes,count,max_png_bytes,raw,n);data=raw;len=n;}if(cache_result.status==TileStatus::Ready)cache_result.status=composite_vector(data,len,job.key.z,job.base,job.config.opacity);std::free(raw);}
            else cache_result.status=composite_png(bytes,count,job.base,job.config.opacity);
        }else cache_result.status=job.config.type==OnlineType::MVT?decode_online_vector(bytes,count,job.key.z,cache_result.pixels):decode_png(bytes,count,cache_result.pixels);
        if(cache_result.status==TileStatus::Ready)std::snprintf(cache_result.attribution,sizeof(cache_result.attribution),"%s",job.config.attribution);
    }
    std::free(bytes);return true;
}
void cache_complete(bool ok){if(!ok)cache_result.status=TileStatus::Cancelled;cache_done.store(true,std::memory_order_release);}
bool start_cache(){
    if(cache_tried||!config||!provider_allowed(*config)||config->type==OnlineType::PMTiles||map_auth_active(config->auth)||!config->cache_enabled||!config->url[0]||key.z<config->min_zoom||key.z>config->max_zoom||!storage_stats().accepting)return false;
    cache_tried=true;
    auto* p=storage_allocate(1024);if(!p)return false;
    auto* job=new(p) CacheRead{*config,key,generation,composing?composed.pixels:nullptr};
    cache_result=TileResult{};cache_result.key=key;cache_result.generation=generation;cache_result.pixels=composing?composed.pixels:nullptr;
    cache_done.store(false,std::memory_order_relaxed);cache_pending=true;
    if(!storage_submit_owned_completion("/map-cache",job,sizeof(*job),read_cache,generation,cache_complete,StoragePriority::Interactive)){cache_pending=false;cache_result.pixels=nullptr;previous=TileStatus::Retry;return false;}
    if(composing)composed.pixels=nullptr;current=TileSource::Cache;return true;
}
bool write_cache(const char*,const void* payload,size_t size){
    if(size<sizeof(CacheWrite))return false;
    const auto& job=*static_cast<const CacheWrite*>(payload);
    if(job.bytes!=size-sizeof(CacheWrite))return false;StorageAccess lease;
    if(!lease)return false;
    return online_cache_write(job.config,job.key,static_cast<const uint8_t*>(payload)+sizeof(CacheWrite),job.bytes,job.ttl,job.stored);
}
void enqueue_cache(const OnlineResult& online){
    if(!config||map_auth_active(config->auth)||!config->cache_enabled||!online.cacheable||!online.data||!online.bytes||online.bytes>max_png_bytes||!storage_stats().accepting)return;
    const size_t size=sizeof(CacheWrite)+online.bytes;
    auto* p=storage_allocate(size);if(!p)return;
    new(p) CacheWrite{*config,key,online.bytes,online.cache_ttl,online.cache_stored};std::memcpy(static_cast<uint8_t*>(p)+sizeof(CacheWrite),online.data,online.bytes);
    storage_submit_owned_completion("/map-cache",p,size,write_cache,generation,nullptr,StoragePriority::Background);
}
bool network_allowed(){return network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;}
bool start(TileSource s){
    current=s;
    if(s==TileSource::Offline){offline_tried=true;parent_tried=!config;bool ok=request_tile(key,generation,visible_next.z==key.z?&visible_next:nullptr,parent_tried);if(!ok)previous=TileStatus::Retry;return ok;}
    if(s==TileSource::Online){
        online_tried=true;
        if(network_retry_at[provider_slot]&&int32_t(millis()-network_retry_at[provider_slot])<0)return false;
        bool ok=config&&online_request(*config,key,revision,raster,true,composing?composed.pixels:nullptr);if(ok&&composing)composed.pixels=nullptr;return ok;
    }
    return false;
}
void dispose(TileResult& r){std::free(r.pixels);r.pixels=nullptr;}
void drain(){
    if(cache_pending&&cache_done.load(std::memory_order_acquire)){dispose(cache_result);cache_pending=false;}
    TileResult local;if(poll_tile(local))dispose(local);
    OnlineResult online;if(online_poll(online)){std::free(online.data);std::free(online.pixels);}
}
}
TileSource first_source(Connectivity mode,bool local,bool remote){
    if(mode==Connectivity::Online&&remote)return TileSource::Online;
    if(local)return TileSource::Offline;
    return mode!=Connectivity::Offline&&remote?TileSource::Online:TileSource::None;
}
TileSource fallback_source(TileSource first,bool local,bool remote){
    if(first==TileSource::Offline&&remote)return TileSource::Online;
    if(first==TileSource::Online&&local)return TileSource::Offline;
    return TileSource::None;
}
uint32_t online_zoom_mask(const OnlineConfig& c,bool raster_allowed){
    if(!online_source_allowed(c,raster_allowed,true)||c.mode==Connectivity::Offline)return 0;
    uint32_t mask=0;for(unsigned z=c.min_zoom;z<=c.max_zoom;++z)mask|=1u<<z;return mask;
}
uint32_t providers_zoom_mask(const OnlineConfig& first,const OnlineConfig& second,bool allow_raster,bool allow_vector){
    if(first.mode==Connectivity::Offline){uint32_t mask=0;for(const auto& c:{first,second})if(c.cache_enabled&&!map_auth_active(c.auth)&&c.type!=OnlineType::PMTiles&&online_source_allowed(c,allow_raster,allow_vector))for(unsigned z=c.min_zoom;z<=c.max_zoom;++z)mask|=1u<<z;return mask;}
    uint32_t mask=0;for(auto c:{first,second}){c.mode=first.mode;if(!online_source_allowed(c,allow_raster,allow_vector))continue;mask|=online_zoom_mask(c,allow_raster);}
    return mask;
}
void source_configure_providers(const OnlineConfig& first,const OnlineConfig& second,bool allow_raster,bool allow_vector,bool use_hybrid){
    source_cancel();hybrid=use_hybrid;raster=allow_raster;vector_allowed=allow_vector;
    if(!providers){auto* p=storage_allocate(std::max<size_t>(1024,2*sizeof(OnlineConfig)));if(p){providers=static_cast<OnlineConfig*>(p);new(providers) OnlineConfig{};new(providers+1) OnlineConfig{};}}
    if(providers){providers[0]=first;providers[1]=second;providers[1].mode=first.mode;config=providers;provider_order[0]=0;provider_order[1]=1;if(online_source_precedes(providers[1],1,providers[0],0,SourceRole::Base)){provider_order[0]=1;provider_order[1]=0;}}for(auto& deadline:network_retry_at)deadline=0;
}
void source_configure(const OnlineConfig& c,bool allow_raster){OnlineConfig disabled;disabled.selected=0;source_configure_providers(c,disabled,allow_raster,allow_raster);}
bool select_provider(unsigned from){
    if(!providers)return false;
    for(unsigned pos=from;pos<online_provider_count;++pos){unsigned i=provider_order[pos];if(online_source_role(providers[i])==SourceRole::Base&&online_source_covers(providers[i],key,raster,vector_allowed)){provider_cursor=pos;provider_slot=i;config=providers+i;cache_tried=online_tried=false;remote_available=online_eligible(*config,key,raster)&&network_allowed();return true;}}
    return false;
}
bool source_can_prefetch_local(){
    // A default selected=1 with an empty URL is not a provider. Treat
    // it as local-only so offline prefetch/recovery is actually reachable.
    return !providers||(!(providers[0].selected&&providers[0].url[0])&&
                         !(providers[1].selected&&providers[1].url[0]));
}
bool source_request(TileKey k,uint32_t gen,bool local,const TileKey* next){
    if(active)return false;
    drain();if(tile_pending()||online_pending()||cache_pending)return false;
    visible_next=next?*next:TileKey{-1,0,0};
    key=k;generation=gen;composing=false;local_composing=false;base_remote=false;base_slot=online_provider_count;overlay_cursor=0;local_available=local;cancelled=false;previous=TileStatus::Missing;
    cache_tried=online_tried=offline_tried=parent_tried=false;
    provider_slot=0;provider_cursor=0;config=nullptr;remote_available=false;select_provider(0);
    const auto mode=providers?providers[0].mode:Connectivity::Offline;
    if(mode!=Connectivity::Online&&local&&start(TileSource::Offline)){active=true;return true;}
    if(start_cache()){active=true;return true;}
    if(remote_available&&start(TileSource::Online)){active=true;return true;}
    if(remote_available){previous=TileStatus::Retry;if(!network_retry_at[provider_slot]||int32_t(millis()-network_retry_at[provider_slot])>=0)network_retry_at[provider_slot]=millis()+5000;}
    if(local&&!offline_tried&&start(TileSource::Offline)){active=true;return true;}
    // No eligible source is a completed miss, not an endlessly rejected submission.
    current=TileSource::None;active=true;return true;
}
void add_credit(const char* credit){if(!credit||!*credit||std::strstr(composed.attribution,credit))return;size_t n=std::strlen(composed.attribution);if(n<sizeof(composed.attribution)-1)std::snprintf(composed.attribution+n,sizeof(composed.attribution)-n,"%s%s",n?" | ":"",credit);}
bool next_overlay(){
    if(!providers||!composed.pixels)return false;
    while(overlay_cursor<online_provider_count){
        unsigned i=overlay_order[overlay_cursor++];auto& c=providers[i];auto role=online_source_role(c);
        if(i==base_slot||!online_source_covers(c,key,raster,vector_allowed))continue;
        if(role==SourceRole::Base&&!(hybrid&&c.type==OnlineType::MVT&&!base_remote))continue;
        provider_slot=i;config=&c;cache_tried=online_tried=false;remote_available=online_eligible(c,key,raster)&&network_allowed();
        if(start_cache())return true;if(remote_available&&start(TileSource::Online))return true;
    }return false;
}
bool source_poll(TileResult& out){
    if(!active){drain();return false;}
    TileResult next;next.key=key;next.generation=generation;
    if(current==TileSource::Offline){
        if(!poll_tile(next)){
            if(tile_pending())return false;
            next.status=TileStatus::Cancelled;
        }
    }else if(current==TileSource::Cache){
        if(!cache_done.load(std::memory_order_acquire))return false;
        cache_pending=false;next=cache_result;cache_result=TileResult{};
    }else if(current==TileSource::Online){
        OnlineResult online;if(!online_poll(online))return false;
        next.status=online.status;next.pixels=online.pixels;
        if(online.revision!=revision||online.key!=key)next.status=TileStatus::Cancelled;
        if(next.status==TileStatus::Ready&&config)std::snprintf(next.attribution,sizeof(next.attribution),"%s",config->attribution);
        if(next.status==TileStatus::Ready&&online.revision==revision&&!cancelled&&storage_stats().media_generation==generation)enqueue_cache(online);
        std::free(online.data);
        if(next.status==TileStatus::Retry||online.http==429)network_retry_at[provider_slot]=millis()+(online.http==429?60000:5000);
    }else next.status=previous;
    if(cancelled||next.generation!=generation||storage_stats().media_generation!=generation){dispose(next);dispose(composed);active=composing=local_composing=false;return false;}
    if(local_composing){local_composing=false;if(next.pixels){composed.pixels=next.pixels;next.pixels=nullptr;add_credit(next.attribution);}if(next_overlay())return false;out=composed;composed=TileResult{};active=composing=false;return true;}
    if(composing){
        if(next.pixels){composed.pixels=next.pixels;next.pixels=nullptr;}
        if(next.status==TileStatus::Ready)add_credit(next.attribution);
        if(current==TileSource::Cache&&next.status!=TileStatus::Ready&&remote_available&&!online_tried&&start(TileSource::Online))return false;
        if(!composed.pixels){composed.status=TileStatus::Retry;out=composed;composed=TileResult{};active=composing=false;return true;}
        if(next_overlay())return false;
        out=composed;composed=TileResult{};active=composing=false;return true;
    }
    if(next.status==TileStatus::Ready&&next.pixels){
        base_remote=current!=TileSource::Offline;base_slot=base_remote?provider_slot:online_provider_count;
        composed=next;composing=true;overlay_cursor=0;overlay_order[0]=0;overlay_order[1]=1;
        if(providers){auto a=online_source_role(providers[0]),b=online_source_role(providers[1]);if((b==SourceRole::RasterOverlay&&a!=SourceRole::RasterOverlay)||(a==b&&online_source_precedes(providers[1],1,providers[0],0,a))) {overlay_order[0]=1;overlay_order[1]=0;}}
        if(base_remote&&local_available&&request_local_overlays(key,generation,composed.pixels,hybrid&&config&&config->type==OnlineType::PNG)){composed.pixels=nullptr;local_composing=true;current=TileSource::Offline;return false;}
        if(next_overlay())return false;out=composed;composed=TileResult{};active=composing=false;return true;
    }
    dispose(next);
    if(next.status==TileStatus::Retry||next.status==TileStatus::Cancelled)previous=TileStatus::Retry;
    else if(next.status==TileStatus::Invalid&&previous!=TileStatus::Retry)previous=TileStatus::Invalid;
    if(!cache_tried&&start_cache())return false;
    if(!online_tried&&remote_available&&network_allowed()){
        if(start(TileSource::Online))return false;
        previous=TileStatus::Retry;
    }
    if(config&&select_provider(provider_cursor+1)){
        if(start_cache())return false;
        if(remote_available&&start(TileSource::Online))return false;
    }
    if(!offline_tried&&local_available){
        if(start(TileSource::Offline))return false;
        previous=TileStatus::Retry;
    }
    // Configured remote sources get their exact-tile chance first. If all
    // exact sources miss or are invalid, retain the local parent fallback
    // even when an online provider is configured but unavailable.
    if(local_available&&offline_tried&&!parent_tried&&previous!=TileStatus::Retry&&key.z>0){
        parent_tried=true;current=TileSource::Offline;
        if(request_tile(key,generation,nullptr,true))return false;
        previous=TileStatus::Retry;
    }
    if(previous==TileStatus::Retry||previous==TileStatus::Invalid)next.status=previous;
    out=next;active=false;return true;
}
bool source_pending(){return active||tile_pending()||online_pending()||cache_pending;}
bool source_pending_key(TileKey& out){if(!active)return false;out=key;return true;}
void source_cancel(bool full){
    ++revision;cancelled=true;active=false;composing=local_composing=false;dispose(composed);if(full)online_close_session();else online_cancel();
    if(full)cancel_tiles();else supersede_tile();
    drain();
}
void source_release_configuration(){
    source_cancel();
    // The SD cache and network jobs copy OnlineConfig before submission;
    // inactive drain() never consults the UI's configuration.
    std::free(providers);providers=nullptr;config=nullptr;
}
}
