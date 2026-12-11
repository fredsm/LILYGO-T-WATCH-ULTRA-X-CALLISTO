#include "../../src/map_service_data.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    auto* q=new MapQueryRequest;CHECK(valid_map_query(*q));
    q->kind=MapQueryKind::SavedPlace;CHECK(!valid_map_query(*q));q->saved_id=1;CHECK(valid_map_query(*q));
    q->kind=MapQueryKind::Coverage;q->zoom=255;CHECK(!valid_map_query(*q));q->zoom=12;CHECK(valid_map_query(*q));
    RoutePoint a,b;CHECK(route_point(0,0,a)&&route_point(0,1,b));double d,h;CHECK(maps_measure(a,b,d,h)&&d>110000&&d<112000&&h>89&&h<91);
    b.starts_segment=true;CHECK(!maps_measure(a,b,d,h));
    delete q;return 0;
}
