#pragma once
#include "map_search_index.h"
#include "map_provider.h"
namespace maps {
// Worker only. Sink must consume the borrowed hit before returning. A sink
// returning false cancels the visit; emitted counts searchable positions.
using SearchExtractSink=bool(*)(const SearchHit&,void*);
bool extract_search_tile(const uint8_t* bytes,size_t size,TileKey key,SearchExtractSink sink,void* context);
}
