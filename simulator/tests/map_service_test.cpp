#include "../../src/map_service.h"
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    MapLaunchRequest q;CHECK(valid_map_launch(q));
    q.intent=MapIntent::Navigate;q.caller=MapCaller::CarFinder;CHECK(route_point(35,-80,q.location)&&valid_map_launch(q));
    q.location.lat_e7=900000001;CHECK(!valid_map_launch(q));
    q.location.lat_e7=0;q.location.starts_segment=true;CHECK(!valid_map_launch(q));
    q.location.starts_segment=false;q.caller=MapCaller(255);CHECK(!valid_map_launch(q));
    q.caller=MapCaller::GpsTools;q.intent=MapIntent(255);CHECK(!valid_map_launch(q));
    return 0;
}
