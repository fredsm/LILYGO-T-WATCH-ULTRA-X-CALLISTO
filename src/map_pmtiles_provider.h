#pragma once
#include "map_provider.h"
namespace maps {
// Default filenames retained for backward compatibility.
// All calls require a StorageAccess lease. read_pmtiles_tile is worker-only.
constexpr const char* pmtiles_path="/map/region.pmtiles";
enum class TileEncoding:uint8_t {PNG,MVT};
// Worker session cache, valid only for the same mounted media and map view.
// Clear only after the outstanding job has finished, or on the worker.
void begin_pmtiles_cache(uint32_t generation,uint32_t epoch);
void clear_pmtiles_cache();
class Archive;
namespace pmtiles {struct Header;struct Entry;}
// Inspection only, bypasses the live map session cache.
TileStatus validate_sample(Archive& file,const pmtiles::Header& header,const pmtiles::Entry& first,unsigned position);
struct DirectoryCacheStats {uint32_t hits=0,misses=0;size_t bytes=0;
    uint32_t opens=0,header_hits=0,root_hits=0,leaf_hits=0,paired=0;
    uint32_t open_ms=0,directory_ms=0,read_ms=0,inflate_ms=0,render_ms=0,parents=0;
};
DirectoryCacheStats pmtiles_cache_stats();
// Worker-only metadata extraction; gzip shares decoder scratch state.
bool read_map_attribution(char* out,size_t capacity,const char* name=nullptr,bool include_legacy=true);
Metadata pmtiles_metadata(const char* name=nullptr);
TileStatus read_pmtiles_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding=nullptr,const char* name=nullptr,const TileKey* next=nullptr,bool* missing_source=nullptr);
Metadata offline_metadata();
bool offline_available();
TileStatus read_offline_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding=nullptr,const char* name=nullptr,bool* legacy_used=nullptr);
}
