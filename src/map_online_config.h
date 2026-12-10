#pragma once
#include "map_provider.h"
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
};
constexpr unsigned online_provider_count=2;
bool load_online_provider(unsigned slot,OnlineConfig& config);
bool save_online_provider(unsigned slot,const OnlineConfig& config);
bool valid_https_map_url(const char* url);
bool valid_online_config(const OnlineConfig& config);
bool load_online_config(OnlineConfig& config);
bool save_online_config(const OnlineConfig& config);
bool online_tile_url(const OnlineConfig& config,TileKey key,char* out,size_t capacity);
bool online_eligible(const OnlineConfig& config,TileKey key,bool raster_allowed);
const char* connectivity_name(Connectivity mode);
}
