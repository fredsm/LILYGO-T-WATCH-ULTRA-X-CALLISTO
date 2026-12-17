#pragma once
#include "map_search_index.h"
namespace maps {
enum class SearchFilter:uint8_t{All,Personal,MapData,Imported,Online};
struct SearchRequest{char query[128]{};SearchFilter filter=SearchFilter::All;RoutePoint nearby{};bool has_nearby=false;};
struct SearchResults{SearchHit hits[search_result_limit]{};unsigned count=0;SearchReport report{};bool sd_unavailable=false,places_unavailable=false,waypoints_unavailable=false;};
const char* search_source_name(LocationSource);
bool search_add_location(const SearchRequest&,SearchResults&,const GeographicLocation&,const char* address="",const char* category="",bool favorite=false);
// UI snapshots history and imported points before worker submission. Worker adds SD sources.
void search_sd_sources(const SearchRequest&,SearchResults&,SearchCancel cancel=nullptr,void* context=nullptr);
bool search_coordinate(const char* text,GeographicLocation&);
}
