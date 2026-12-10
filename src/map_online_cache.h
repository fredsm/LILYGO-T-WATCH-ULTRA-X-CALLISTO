#pragma once
#include "map_online_config.h"
namespace maps {
constexpr unsigned online_cache_slots=256;
// Storage worker only; caller holds StorageAccess. No network or UI access.
// Fixed direct-mapped disk slots bound storage even across provider changes.
TileStatus online_cache_read(const OnlineConfig& config,TileKey key,uint8_t*& data,size_t& bytes);
bool online_cache_write(const OnlineConfig& config,TileKey key,const uint8_t* data,size_t bytes);
bool online_cache_clear();
}
