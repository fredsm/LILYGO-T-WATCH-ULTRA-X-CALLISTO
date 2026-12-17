#pragma once
#include "map_tile_loader.h"
#include "map_online_config.h"
namespace maps {
enum class TileSource:uint8_t {None,Offline,Online,Cache};
// Pure source ordering. A permitted online provider is always raster.
TileSource first_source(Connectivity mode,bool local,bool remote);
TileSource fallback_source(TileSource first,bool local,bool remote);
void source_configure(const OnlineConfig& config,bool raster_allowed);
void source_configure_providers(const OnlineConfig& first,const OnlineConfig& second,bool raster_allowed,bool vector_allowed,bool hybrid=false);
uint32_t providers_zoom_mask(const OnlineConfig& first,const OnlineConfig& second,bool raster_allowed,bool vector_allowed);
bool source_request(TileKey key,uint32_t generation,bool local,const TileKey* next=nullptr);
// Prefetch only when there are no configured online providers; never starts network access.
bool source_can_prefetch_local();
bool source_poll(TileResult& result);
bool source_pending();
bool source_pending_key(TileKey& key);
void source_cancel(bool full=true);
// Final Maps exit; accepted workers already own copies of provider settings.
void source_release_configuration();
// The viewport may remain usable without SD.
uint32_t online_zoom_mask(const OnlineConfig& config,bool raster_allowed);
}
