#pragma once
#include "map_pmtiles_provider.h"
namespace maps {
// Exact Content-Range, total size and stable strong ETag are required.
bool parse_map_content_range(const char* value,uint64_t offset,uint64_t length,uint64_t& total);
using RemoteRead=TileStatus(*)(void*,uint64_t,size_t,uint8_t*&,uint64_t&);
TileStatus remote_archive_tile(RemoteRead read,void* ctx,TileKey key,uint8_t*& data,size_t& bytes,TileEncoding& encoding);
}
