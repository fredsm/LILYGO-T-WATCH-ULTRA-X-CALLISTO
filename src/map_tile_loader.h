#pragma once
#include "map_provider.h"
namespace maps {
struct TileResult { TileKey key{};uint32_t generation=0;TileStatus status=TileStatus::Cancelled;uint16_t* pixels=nullptr;char attribution[384]{}; };
// UI task only; at most one shared-storage-worker job is outstanding.
// poll transfers ownership of pixels to caller. cancel discards old results
// without blocking the UI; an already running SD operation may finish.
// Offline-only primitives (also used by the source coordinator).
bool request_tile(TileKey key,uint32_t generation);
// On successful submission consumes base pixels; returns them in poll result.
bool request_local_overlays(TileKey key,uint32_t generation,uint16_t* base,bool vector_basemap);
bool poll_tile(TileResult& result);
bool tile_pending();
bool pending_tile_key(TileKey& key);
void cancel_tiles();
// UI only. Refresh scope asynchronously; metadata is published by value.
bool request_scope_index(uint32_t generation);
bool scope_index_metadata(Metadata& out,uint32_t generation);
bool scope_index_pending();
bool scope_index_failed(uint32_t generation);
void invalidate_scope_index();
void stop_scope_index();
void resume_scope_index();
bool scope_index_paused();
void supersede_tile();
}
