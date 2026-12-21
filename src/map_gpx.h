#pragma once
#include "map_route.h"
#include <cstddef>
namespace maps {
constexpr unsigned gpx_route_limit=32,gpx_waypoint_limit=128;
constexpr size_t gpx_file_limit=8*1024*1024;
struct GpxLine {unsigned first=0,count=0;bool track=false;bool boundary=false;char name[64]{};bool recorded=false,simplified=false;};
struct GpxWaypoint {RoutePoint point;char name[64]{};};
struct GpxData {
    RoutePoint* points=nullptr;unsigned capacity=0,count=0;
    GpxLine lines[gpx_route_limit];unsigned line_count=0;
    GpxWaypoint waypoints[gpx_waypoint_limit];unsigned waypoint_count=0;
    // Optional caller-owned capacity-element scratch for recorded GPX times.
    // Null keeps the ordinary route/import path unchanged.
    uint32_t* utc=nullptr;
};
enum class GpxStatus {Ready,Invalid,Limit,Unavailable};
using GpxRead=size_t(*)(void*,uint8_t*,size_t);
// Caller owns point storage and output. No partial results on failure.
GpxStatus parse_gpx(GpxRead read,void* context,GpxData& out);
GpxStatus load_gpx(const char* path,GpxData& out);
}
