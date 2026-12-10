#pragma once
#include "map_saved_places.h"
#include "map_scope.h"
namespace maps {
// Portable little-endian sidecar, independent of raster/vector rendering.
// Generated externally; never rebuild by decoding the whole tile archive.
constexpr char search_index_root[]="/maps/index/search";
constexpr unsigned search_record_limit=1000000,search_result_limit=32;
constexpr size_t search_record_bytes=256,search_header_bytes=32;
enum class SearchKind:uint8_t{Place,Street,Address,Poi,Trail};
struct SearchHit {
    GeographicLocation location{};
    SearchKind kind=SearchKind::Place;
    char address[128]{},category[32]{};
    uint16_t score=0;
    uint32_t distance_m=UINT32_MAX;
};
struct SearchReport{unsigned scanned=0,matched=0,files=0,invalid=0;bool cancelled=false,limited=false;};
using SearchCancel=bool(*)(void*);
bool valid_search_index_path(const char* path);
// Caller holds StorageAccess; worker only. Scans bounded records in chunks,
// keeps only best 32 hits in caller buffer, checks whole-file checksum.
// On invalid file, its partial results are discarded.
bool search_index_file(const char* path,const char* query,const RoutePoint* nearby,
                       SearchHit* hits,unsigned capacity,unsigned& count,
                       SearchReport& report,SearchCancel cancel=nullptr,void* context=nullptr);
bool search_hit_precedes(const SearchHit& a,const SearchHit& b);
void merge_search_hit(SearchHit* hits,unsigned capacity,unsigned& count,const SearchHit& hit);
}
