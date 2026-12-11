#pragma once
#include "map_service.h"
#include "map_search.h"
#include "map_library_index.h"
namespace maps {
// Trusted main/UI-task API. Adapters must separately authorize location,
// personal data and routing access. No screen changes or radio acquisition.
enum class MapQueryKind:uint8_t {Search,SavedPlace,Sources,Coverage,OfflineRoute};
enum class MapQueryStatus:uint8_t {Working,Ready,Partial,NotFound,Invalid,Denied,Busy,Unavailable,Cancelled};
struct MapQueryRequest {
    MapQueryKind kind=MapQueryKind::Search;
    SearchRequest search{};
    uint32_t saved_id=0;
    RoutePoint point{};
    uint8_t zoom=12;
    RoutingRequest routing{};
};
constexpr unsigned service_source_limit=16;
struct MapSourceSummary {
    char path[scope_path_capacity]{};
    uint8_t min_zoom=0,max_zoom=0,tile_type=0;
    bool bounded=false;
};
struct MapQueryResult {
    MapQueryKind kind=MapQueryKind::Search;
    MapQueryStatus status=MapQueryStatus::Unavailable;
    SearchResults search{};
    GeographicLocation place{};
    MapSourceSummary sources[service_source_limit]{};
    unsigned source_count=0,total_sources=0;
    bool coverage_known=false,covered=false,truncated=false;
    RoutingStatus routing_status=RoutingStatus::Idle;
    CalculatedRoute* route=nullptr;
};
struct MapLocationSnapshot {RoutePoint point{};bool live=false;uint32_t age_ms=UINT32_MAX;};
bool valid_map_query(const MapQueryRequest&);
bool maps_location(MapLocationSnapshot&);
bool maps_measure(const RoutePoint&,const RoutePoint&,double& distance_m,double& bearing_deg);
// Single in-flight query. Results are ticket-bound and owned by service;
// poll copies into caller output, transferring route ownership. Free via
// maps_query_release. Caller must release previous output before reuse.
MapQueryStatus maps_query_start(const MapQueryRequest&,uint32_t& ticket);
MapQueryStatus maps_query_poll(uint32_t ticket,MapQueryResult&);
void maps_query_cancel(uint32_t ticket);
// Main-task maintenance, including when no client is polling.
void maps_query_tick();
void maps_query_release(MapQueryResult&);
}
