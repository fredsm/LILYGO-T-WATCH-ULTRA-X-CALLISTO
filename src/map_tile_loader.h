#pragma once
#include "map_provider.h"
namespace maps {
struct TileResult { TileKey key{};uint32_t generation=0;TileStatus status=TileStatus::Cancelled;uint16_t* pixels=nullptr;char attribution[384]{}; };
// UI task only; at most one shared-storage-worker job is outstanding.
// poll transfers ownership of pixels to caller. cancel discards old results
// without blocking the UI; an already running SD operation may finish.
bool request_tile(TileKey key,uint32_t generation);
bool poll_tile(TileResult& result);
bool tile_pending();
bool pending_tile_key(TileKey& key);
void cancel_tiles();
}
