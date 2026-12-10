#include "map_source_loader.h"
#include "map_online_worker.h"
#include "network_access.h"
#include "radio_manager.h"
#include "storage_manager.h"
#include <Arduino.h>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
OnlineConfig* config=nullptr;
bool raster=true,active=false,local_available=false,remote_available=false,attempted_fallback=false,cancelled=false;
TileSource current=TileSource::None;
TileKey key{};
uint32_t generation=0,revision=1,network_retry_at=0;
TileStatus previous=TileStatus::Missing;
bool network_allowed(){return network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;}
bool start(TileSource s){
    current=s;
    if(s==TileSource::Offline)return request_tile(key,generation);
    if(s==TileSource::Online){
        if(network_retry_at&&int32_t(millis()-network_retry_at)<0)return false;
        return config&&online_request(*config,key,revision,raster,true);
    }
    return false;
}
void dispose(TileResult& r){std::free(r.pixels);r.pixels=nullptr;}
void drain(){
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
    if(!raster_allowed||c.mode==Connectivity::Offline||!valid_online_config(c))return 0;
    uint32_t mask=0;for(unsigned z=c.min_zoom;z<=c.max_zoom;++z)mask|=1u<<z;return mask;
}
void source_configure(const OnlineConfig& c,bool allow_raster){
    source_cancel();raster=allow_raster;
    if(!config){auto* p=storage_allocate(1024);if(p)config=new(p) OnlineConfig{};}
    if(config)*config=c;network_retry_at=0;
}
bool source_request(TileKey k,uint32_t gen,bool local){
    if(active)return false;
    drain();if(tile_pending()||online_pending())return false;
    key=k;generation=gen;local_available=local;attempted_fallback=false;cancelled=false;previous=TileStatus::Missing;
    remote_available=config&&online_eligible(*config,k,raster)&&network_allowed();
    auto first=first_source(config?config->mode:Connectivity::Offline,local,remote_available);
    if(start(first)){active=true;return true;}
    if(first==TileSource::Online){network_retry_at=millis()+5000;attempted_fallback=true;previous=TileStatus::Retry;
        if(start(fallback_source(first,local,false))){active=true;return true;}}
    current=TileSource::None;return false;
}
bool source_poll(TileResult& out){
    if(!active){drain();return false;}
    TileResult next;next.key=key;next.generation=generation;
    if(current==TileSource::Offline){
        if(!poll_tile(next)){
            if(tile_pending())return false;
            next.status=TileStatus::Cancelled;
        }
    }else if(current==TileSource::Online){
        OnlineResult online;if(!online_poll(online))return false;
        std::free(online.data);next.status=online.status;next.pixels=online.pixels;
        if(online.revision!=revision||online.key!=key)next.status=TileStatus::Cancelled;
        if(next.status==TileStatus::Ready&&config)std::snprintf(next.attribution,sizeof(next.attribution),"%s",config->attribution);
        if(next.status==TileStatus::Retry||online.http==429)network_retry_at=millis()+(online.http==429?60000:5000);
    }else next.status=TileStatus::Cancelled;
    if(cancelled||next.generation!=generation){dispose(next);active=false;return false;}
    if(next.status==TileStatus::Ready&&next.pixels){out=next;active=false;return true;}
    dispose(next);
    if(!attempted_fallback){
        attempted_fallback=true;previous=next.status;
        auto fallback=fallback_source(current,local_available,remote_available&&network_allowed());
        if(start(fallback))return false;
        if(fallback!=TileSource::None)next.status=TileStatus::Retry;
    }
    // Transient network failure should not become a permanent missing tile.
    if(previous==TileStatus::Retry||next.status==TileStatus::Cancelled)next.status=TileStatus::Retry;
    out=next;active=false;return true;
}
bool source_pending(){return active||tile_pending()||online_pending();}
bool source_pending_key(TileKey& out){if(!active)return false;out=key;return true;}
void source_cancel(bool full){
    ++revision;cancelled=true;active=false;online_cancel();
    if(full)cancel_tiles();else supersede_tile();
    drain();
}
}
