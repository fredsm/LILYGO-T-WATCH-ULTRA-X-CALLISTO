#pragma once
#include "map_routing.h"
namespace maps {
// Internal C++ contract; never expose function pointers or struct layouts
// as an untrusted add-on or HTTP ABI. UI task only for presentation requests.
constexpr unsigned maps_service_version=1;
enum class MapIntent:uint8_t {Open,ShowLocation,Navigate};
enum class MapServiceStatus:uint8_t {Ready,Invalid,Denied,Busy,Unavailable};
enum class MapCaller:uint8_t {GpsTools,CarFinder,Waypoints,SavedPlaces,History,Observation};
struct MapLaunchRequest {
    MapIntent intent=MapIntent::Open;
    MapCaller caller=MapCaller::GpsTools;
    RoutePoint location{};
};
bool valid_map_launch(const MapLaunchRequest&);
const char* map_service_status_name(MapServiceStatus);
// Implemented by the presentation adapter; trusted built-in callers only.
MapServiceStatus maps_open(const MapLaunchRequest&);
}
