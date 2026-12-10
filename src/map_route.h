#pragma once
#include "map_geometry.h"
#include <cstddef>
#include <cstdint>
namespace maps {
// Compact geographic coordinates, independent of zoom and rendering.
// E7 preserves centimetre-scale precision without doubles in storage.
struct RoutePoint {int32_t lat_e7=0,lon_e7=0;bool starts_segment=false;};
constexpr unsigned route_point_limit=8192;
struct RouteProgress {
    bool valid=false;
    unsigned segment=0;
    double fraction=0,off_route_m=0,along_m=0,remaining_m=0,total_m=0;
    map_geometry::Coordinate nearest{},ahead{};
    double bearing=0;
};
bool route_point(double lat,double lon,RoutePoint& out);
map_geometry::Coordinate route_coordinate(const RoutePoint& p);
double route_distance(map_geometry::Coordinate a,map_geometry::Coordinate b);
// Caller supplies count cumulative distances; disconnected segments add no distance.
bool route_distances(const RoutePoint* points,unsigned count,float* cumulative);
RouteProgress route_progress(const RoutePoint* points,const float* cumulative,unsigned count,
                             map_geometry::Coordinate location,bool reverse=false,
                             double lookahead_m=30);
}
