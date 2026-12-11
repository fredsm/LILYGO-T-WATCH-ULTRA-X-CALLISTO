#include "../../src/map_native_maneuvers.h"
#include <cstdio>
#include <memory>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    auto r=std::make_unique<CalculatedRoute>();
    auto set=[&](unsigned i,double a,double b){return route_point(a,b,r->points[i]);};
    r->count=3;CHECK(set(0,0,0)&&set(1,.001,0)&&set(2,.002,0));
    CHECK(generate_native_maneuvers(*r)&&r->maneuver_count==2);
    CHECK(r->maneuvers[0].type==ManeuverType::Start&&r->maneuvers[1].type==ManeuverType::Arrive);
    CHECK(set(2,.001,.001));CHECK(generate_native_maneuvers(*r)&&r->maneuver_count==3&&r->maneuvers[1].type==ManeuverType::Right&&r->maneuvers[1].point_index==1);
    CHECK(set(2,.001,-.001));CHECK(generate_native_maneuvers(*r)&&r->maneuvers[1].type==ManeuverType::Left);
    CHECK(set(2,.002,.001));CHECK(generate_native_maneuvers(*r)&&r->maneuvers[1].type==ManeuverType::SlightRight);
    CHECK(set(2,0,0));CHECK(generate_native_maneuvers(*r)&&r->maneuvers[1].type==ManeuverType::UTurn);
    CHECK(set(0,0,179.999)&&set(1,0,-180)&&set(2,0,-179.999));
    CHECK(generate_native_maneuvers(*r)&&r->maneuver_count==2);
    r->count=4;CHECK(set(0,0,0)&&set(1,.001,0)&&set(2,.001,0)&&set(3,.001,.001));
    CHECK(generate_native_maneuvers(*r)&&r->maneuver_count==3&&r->maneuvers[1].type==ManeuverType::Right);
    r->points[2].starts_segment=true;CHECK(!generate_native_maneuvers(*r)&&!r->maneuver_count);r->points[2].starts_segment=false;
    CHECK(!generate_native_maneuvers(*r,[](void*){return true;})&&!r->maneuver_count);
    r->count=1000;for(unsigned i=0;i<r->count;++i)CHECK(set(i,.001*(i/2),.001*((i+1)/2)));
    CHECK(generate_native_maneuvers(*r)&&r->maneuver_count==routing_maneuver_limit);
    CHECK(r->maneuvers[r->maneuver_count-1].type==ManeuverType::Arrive&&r->maneuvers[r->maneuver_count-1].point_index==999);
    for(unsigned i=1;i<r->maneuver_count;++i)CHECK(r->maneuvers[i].point_index>r->maneuvers[i-1].point_index);
    return 0;
}
