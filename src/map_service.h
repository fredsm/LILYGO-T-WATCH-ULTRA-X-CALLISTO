#pragma once
#include "map_routing.h"
#include "map_scope.h"
namespace maps {
// Internal C++ contract; never expose function pointers or struct layouts
// as an untrusted add-on or HTTP ABI. UI task only for presentation requests.
constexpr unsigned maps_service_version=1;
enum class MapIntent:uint8_t {Open,ShowLocation,Navigate};
enum class MapServiceStatus:uint8_t {Ready,Invalid,Denied,Busy,Unavailable};
enum class MapCaller:uint8_t {GpsTools,CarFinder,Waypoints,SavedPlaces,History,Observation,Addon,TrackLogger};
struct MapLaunchRequest {
    MapIntent intent=MapIntent::Open;
    MapCaller caller=MapCaller::GpsTools;
    RoutePoint location{};
};
bool valid_map_launch(const MapLaunchRequest&);
const char* map_service_status_name(MapServiceStatus);
constexpr unsigned service_marker_limit=32,service_line_limit=2048;
struct MapServiceMarker {RoutePoint point{};char label[32]{};};
struct MapPresentation {
    const MapServiceMarker* markers=nullptr;unsigned marker_count=0;
    const RoutePoint* line=nullptr;unsigned line_count=0;
};
bool valid_map_presentation(const MapPresentation&);
// Copies supplied data before returning. One temporary layer, no file writes.
// The caller retains ownership of input buffers.
MapServiceStatus maps_present(const MapLaunchRequest&,const MapPresentation&);
enum class MapNavigationMode:uint8_t {Direct,CalculateOffline};
struct MapNavigationRequest {
    MapLaunchRequest launch{};
    MapNavigationMode mode=MapNavigationMode::Direct;
    TravelProfile profile=TravelProfile::Hiking;
    bool avoid_highways=false,prefer_trails=true;
};
bool valid_map_navigation(const MapNavigationRequest&);
// Opens Maps and optionally queues offline calculation after a fresh GPS fix.
// Never delegates automatically; remote routing must be selected in Maps.
MapServiceStatus maps_navigate(const MapNavigationRequest&);
// Implemented by the presentation adapter; trusted built-in callers only.
MapServiceStatus maps_open(const MapLaunchRequest&);
// Temporary GPS file selection, never saved to the collection settings.
bool valid_history_selection(MapCaller caller,const Scope& selection);
MapServiceStatus maps_open_history(MapCaller caller,const Scope& selection);
}
