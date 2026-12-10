#pragma once
#include "map_library_index.h"
namespace maps {
constexpr char active_index_path[]="/maps/index/active.bin";
// Active cache excludes legacy XYZ metadata, which is refreshed separately.
uint32_t active_fingerprint(const Scope& scope,const LayerRules* rules,const LibraryIndex& library);
bool read_active_index(uint32_t fingerprint,SpatialIndex& out);
bool write_active_index(uint32_t fingerprint,const SpatialIndex& index);
bool build_active_index(const Scope& scope,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out);
bool load_active_index(const Scope& scope,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out);
}
