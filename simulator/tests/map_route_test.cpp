#include "../../src/map_route.h"
#include <cmath>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    RoutePoint p[4];float d[4];
    CHECK(route_point(35,-80,p[0])&&route_point(35.001,-80,p[1])&&route_point(35.002,-80,p[2]));
    CHECK(!route_point(91,0,p[3]));CHECK(route_distances(p,3,d));
    CHECK(d[2]>222&&d[2]<223);
    auto r=route_progress(p,d,3,{35.0005,-80});
    CHECK(r.valid&&r.off_route_m<1&&r.along_m>55&&r.along_m<56&&r.remaining_m>166&&r.bearing<1);
    r=route_progress(p,d,3,{35.0005,-80},true);
    CHECK(r.valid&&r.bearing>179&&r.bearing<181&&r.remaining_m>55&&r.remaining_m<56);
    r=route_progress(p,d,3,{35.0005,-80.001});CHECK(r.valid&&r.off_route_m>90&&r.off_route_m<92);
    CHECK(route_point(36,-80,p[3]));p[3].starts_segment=true;CHECK(route_distances(p,4,d)&&d[3]==d[2]);
    r=route_progress(p,d,4,{35.002,-80});CHECK(r.valid&&r.ahead.lat<35.003);
    CHECK(route_point(0,179.999,p[0])&&route_point(0,-179.999,p[1]));
    CHECK(route_distances(p,2,d)&&d[1]>222&&d[1]<223);
    r=route_progress(p,d,2,{0,180});CHECK(r.valid&&r.off_route_m<1&&r.along_m>110&&r.along_m<112);
    CHECK(!route_progress(p,d,1,{0,0}).valid);
    return 0;
}
