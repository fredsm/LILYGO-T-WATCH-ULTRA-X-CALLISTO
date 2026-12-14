#pragma once
#include "map_library_index.h"
namespace maps {
// Derived from the catalog and current rules, never persisted.
bool build_active_index(const Scope& scope,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out);
}
