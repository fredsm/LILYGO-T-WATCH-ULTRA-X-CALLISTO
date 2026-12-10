#pragma once
#include "map_provider.h"
#include "map_scope.h"
#include "map_auth.h"
#include <cstdint>
namespace maps {
enum class Connectivity:uint8_t {Offline,Auto,Online};
enum class OnlineType:uint8_t {PNG,MVT,PMTiles};
struct OnlineConfig {
    uint8_t version=1;
    Connectivity mode=Connectivity::Offline;
    uint8_t min_zoom=0,max_zoom=18;
    char url[256]{}; // explicit HTTPS XYZ PNG template; no default external service
    char attribution[128]{};
    uint8_t cache_enabled=0; // explicit provider permission; default off
    OnlineType type=OnlineType::PNG;
    uint8_t selected=1;
    SourceRole role=SourceRole::Auto;
    uint8_t priority=0,group=0,opacity=100,order=0;
    MapAuth auth;
    // PMTiles encoding may be unknown until its header is read; explicit
    // overlay role constrains the accepted actual tile encoding.
};
constexpr unsigned online_provider_count=2;
bool load_online_provider(unsigned slot,OnlineConfig& config);
bool save_online_provider(unsigned slot,const OnlineConfig& config);
bool valid_https_map_url(const char* url);
SourceRole online_source_role(const OnlineConfig& config);
bool online_source_allowed(const OnlineConfig& config,bool raster_allowed,bool vector_allowed);
bool online_source_covers(const OnlineConfig& config,TileKey key,bool raster_allowed,bool vector_allowed);
bool online_source_precedes(const OnlineConfig& a,unsigned a_slot,const OnlineConfig& b,unsigned b_slot,SourceRole role);
bool valid_online_config(const OnlineConfig& config);
bool load_online_config(OnlineConfig& config);
bool save_online_config(const OnlineConfig& config);
bool online_tile_url(const OnlineConfig& config,TileKey key,char* out,size_t capacity);
bool online_eligible(const OnlineConfig& config,TileKey key,bool raster_allowed);
const char* connectivity_name(Connectivity mode);
}
