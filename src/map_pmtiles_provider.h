#pragma once
#include "map_provider.h"
namespace maps {
// Fixed archive selection for Phase 3. Map Manager will make this configurable.
// All calls require a StorageAccess lease. read_pmtiles_tile is worker-only.
constexpr const char* pmtiles_path="/map/region.pmtiles";
enum class TileEncoding:uint8_t {PNG,MVT};
Metadata pmtiles_metadata();
TileStatus read_pmtiles_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding=nullptr);
Metadata offline_metadata();
bool offline_available();
TileStatus read_offline_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding=nullptr);
}
