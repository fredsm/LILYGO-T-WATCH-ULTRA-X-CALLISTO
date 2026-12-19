#pragma once
#include "map_provider.h"
#include "map_scope.h"
#include "map_pmtiles_provider.h"
namespace maps {
struct TileResult { TileKey key{};uint32_t generation=0;TileStatus status=TileStatus::Cancelled;uint16_t* pixels=nullptr;char attribution[384]{}; };
// UI task only; at most one shared-storage-worker job is outstanding.
// poll transfers ownership of pixels to caller. cancel discards old results
// without blocking the UI; an already running SD operation may finish.
// Offline-only primitives (also used by the source coordinator).
bool request_tile(TileKey key,uint32_t generation,const TileKey* next=nullptr,bool allow_parent=false);
DirectoryCacheStats last_tile_stats(); // UI snapshot, survives closing the map.
// Expand just the requested quadrant of a decoded parent, in place.
inline void expand_parent(uint16_t* pixels,TileKey key,unsigned levels){
    if(!pixels||levels<1||levels>3)return;
    const unsigned side=256u>>levels,mask=(1u<<levels)-1;
    const unsigned ox=(unsigned(key.x)&mask)*side,oy=(unsigned(key.y)&mask)*side;
    // Compact forward, then expand backward. Neither pass overwrites unread pixels.
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)
        pixels[y*side+x]=pixels[(oy+y)*256+ox+x];
    for(int y=255;y>=0;--y)for(int x=255;x>=0;--x)
        pixels[y*256+x]=pixels[(y>>levels)*side+(x>>levels)];
}
// On successful submission consumes base pixels; returns them in poll result.
bool request_local_overlays(TileKey key,uint32_t generation,uint16_t* base,bool vector_basemap);
bool poll_tile(TileResult& result);
bool tile_pending();
bool pending_tile_key(TileKey& key);
void cancel_tiles();
// UI only. Refresh scope asynchronously; metadata is published by value.
bool request_scope_index(uint32_t generation);
bool scope_index_metadata(Metadata& out,uint32_t generation);
bool scope_index_zoom_at(map_geometry::Coordinate point,uint32_t generation,uint32_t& mask);
bool scope_region_name(double lat,double lon,uint32_t generation,char* out,size_t capacity);
bool scope_index_pending();
bool scope_index_failed(uint32_t generation);
bool consume_missing_scope_source(); // UI only; ignores reports from obsolete index revisions.
void invalidate_scope_index();
void refresh_scope_index_rules(const Scope& scope,const LayerRules& rules);
// UI task: release the live index after any cancelled worker has drained.
void release_scope_index();
void scope_index_maintenance();
void stop_scope_index();
void resume_scope_index();
bool scope_index_paused();
void supersede_tile();
}
