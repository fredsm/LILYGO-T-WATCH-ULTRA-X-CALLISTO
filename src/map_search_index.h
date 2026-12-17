#pragma once
#include "map_saved_places.h"
#include "map_scope.h"
namespace maps {
// Portable little-endian GSI2 sidecar. See docs/gsi2.md.
constexpr char search_index_root[]="/maps/index/search";
constexpr unsigned search_record_limit=1000000,search_result_limit=32;
constexpr unsigned search_token_limit=2000000,search_posting_limit=16000000;
constexpr unsigned search_candidate_limit=8192,search_prefix_limit=1024;
constexpr size_t search_header_bytes=64,search_token_bytes=32,search_token_entry_bytes=44;
constexpr size_t search_posting_bytes=8,search_directory_bytes=12,search_max_record_bytes=233;
enum class SearchKind:uint8_t{Place,Street,Address,Poi,Trail};
struct SearchHit {
    GeographicLocation location{};
    SearchKind kind=SearchKind::Place;
    char address[128]{},category[32]{};
    uint16_t score=0;
    uint32_t distance_m=UINT32_MAX;
};
struct SearchReport{unsigned scanned=0,matched=0,files=0,invalid=0,examined=0;bool cancelled=false,limited=false;};
using SearchCancel=bool(*)(void*);
bool valid_search_index_path(const char* path);
// Caller holds StorageAccess; worker only. Binary-search token dictionary,
// verify visited postings/records, retain only the best matching results.
// Invalid/cancelled files publish no partial results.
bool search_index_file(const char* path,const char* query,const RoutePoint* nearby,
                       SearchHit* hits,unsigned capacity,unsigned& count,
                       SearchReport& report,SearchCancel cancel=nullptr,void* context=nullptr);
bool search_hit_precedes(const SearchHit& a,const SearchHit& b);
void merge_search_hit(SearchHit* hits,unsigned capacity,unsigned& count,const SearchHit& hit);
}
