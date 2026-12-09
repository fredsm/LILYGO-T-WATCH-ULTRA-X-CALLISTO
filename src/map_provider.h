#pragma once
#include "map_geometry.h"
#include <cstdint>
#include <cstddef>
#include <cstdio>

namespace maps {
constexpr int max_zoom=18;
struct TileKey { int z,x,y; };
inline bool operator==(TileKey a,TileKey b){return a.z==b.z&&a.x==b.x&&a.y==b.y;}
inline bool operator!=(TileKey a,TileKey b){return !(a==b);}
constexpr size_t max_png_bytes=512*1024;
enum class TileStatus : uint8_t { Ready, Missing, Invalid, Retry, Cancelled };
struct Metadata {
    uint32_t zoom_levels=0;
    int min_zoom=0,max_zoom=maps::max_zoom;
    bool has_region=false;
    map_geometry::Coordinate region{};
    char attribution[192]{};
};
inline bool png_path(TileKey key,char* out,size_t size){
    if(!out||!size)return false;
    out[0]=0;
    if(key.z<0||key.z>max_zoom)return false;
    const int n=1<<key.z;
    if(key.x<0||key.x>=n||key.y<0||key.y>=n)return false;
    const int len=std::snprintf(out,size,"A:/map/%d/%d/%d.png",key.z,key.x,key.y);
    if(len<0||size_t(len)>=size){out[0]=0;return false;}
    return true;
}
// Synchronous legacy interface. Calls must hold StorageAccess.
// A future asynchronous byte-provider interface will not depend on LVGL paths.
class Provider {
public:
    virtual ~Provider()=default;
    virtual bool available()=0;
    virtual Metadata metadata()=0;
    virtual bool tile_path(TileKey key,char* out,size_t size)=0;
    virtual bool tile_exists(const char* path)=0;
    // Caller owns returned compressed bytes (free-compatible).
    virtual TileStatus read_tile(TileKey key,uint8_t*& data,size_t& bytes)=0;
};
Provider& legacy_png_provider();
}
