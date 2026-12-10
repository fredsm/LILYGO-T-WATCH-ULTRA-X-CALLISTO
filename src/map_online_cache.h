#pragma once
#include "map_online_config.h"
namespace maps {
constexpr unsigned online_cache_slots=256;
// Bounded per-response freshness policy; zero TTL means no disk admission.
constexpr uint32_t online_cache_default_ttl=86400,online_cache_max_ttl=7*86400;
struct CacheFreshness {
    uint32_t ttl=online_cache_default_ttl,age=0;
    bool prohibited=false,explicit_age=false;
};
void cache_control(CacheFreshness& policy,const char* name,const char* value);
uint32_t cache_remaining(const CacheFreshness& policy);
uint32_t cache_epoch_now();
TileStatus decode_online_vector(const uint8_t* data,size_t bytes,int zoom,uint16_t*& pixels);
bool cache_fresh(uint32_t stored,uint32_t ttl,uint32_t now);
// Storage worker only; caller holds StorageAccess. No network or UI access.
// Fixed direct-mapped disk slots bound storage even across provider changes.
TileStatus online_cache_read(const OnlineConfig& config,TileKey key,uint8_t*& data,size_t& bytes);
bool online_cache_write(const OnlineConfig& config,TileKey key,const uint8_t* data,size_t bytes,uint32_t ttl=online_cache_default_ttl,uint32_t stored=0);
bool online_cache_clear();
}
