#pragma once
#include "map_route.h"
namespace maps {
struct Guidance {
    RouteProgress progress{};
    bool off_route=false,arrived=false,disconnected=false;
    unsigned off_samples=0,on_samples=0;
};
void update_guidance(Guidance& state,const RoutePoint* points,const float* cumulative,unsigned count,map_geometry::Coordinate fix,bool reverse);
}
