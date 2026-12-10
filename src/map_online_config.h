#pragma once
#include "map_provider.h"
#include <cstdint>
namespace maps {
enum class Connectivity:uint8_t {Offline,Auto,Online};
struct OnlineConfig {
    uint8_t version=1;
    Connectivity mode=Connectivity::Offline;
    uint8_t min_zoom=0,max_zoom=18;
    char url[256]{}; // explicit HTTPS XYZ PNG template; no default external service
    char attribution[128]{};
    uint8_t cache_enabled=0; // explicit provider permission; default off
};
bool valid_online_config(const OnlineConfig& config);
bool load_online_config(OnlineConfig& config);
bool save_online_config(const OnlineConfig& config);
bool online_tile_url(const OnlineConfig& config,TileKey key,char* out,size_t capacity);
bool online_eligible(const OnlineConfig& config,TileKey key,bool raster_allowed);
const char* connectivity_name(Connectivity mode);
}
