#include "../../src/map_calculated_guidance.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    auto* r=allocate_calculated_route();CHECK(r);
    r->count=3;r->distance_m=300;r->duration_s=120;r->maneuver_count=2;
    CHECK(route_point(0,0,r->points[0])&&route_point(0,0.001,r->points[1])&&route_point(0,0.002,r->points[2]));
    r->maneuvers[0].point_index=1;r->maneuvers[0].type=ManeuverType::Right;
    r->maneuvers[1].point_index=2;r->maneuvers[1].type=ManeuverType::Arrive;
    float d[3];CHECK(prepare_calculated_guidance(*r,d));
    CalculatedGuidance s;
    CHECK(update_calculated_guidance(s,*r,d,{0,0.0005})&&s.next_maneuver==0&&s.remaining_m>220&&s.remaining_m<230);
    CHECK(s.next_maneuver_m>55&&s.next_maneuver_m<57);
    CHECK(update_calculated_guidance(s,*r,d,{0,0.0015})&&s.next_maneuver==1&&s.remaining_s>=29&&s.remaining_s<=31);
    CHECK(s.next_maneuver_m>55&&s.next_maneuver_m<57);
    CHECK(update_calculated_guidance(s,*r,d,{0,0.00101})&&s.next_maneuver==0&&s.next_maneuver_m==0);
    for(int i=0;i<3;++i)CHECK(update_calculated_guidance(s,*r,d,{0.001,0.001}));
    CHECK(s.guidance.off_route&&s.next_maneuver==-1&&s.next_maneuver_m==0);
    for(int i=0;i<2;++i)CHECK(update_calculated_guidance(s,*r,d,{0,0.002}));
    CHECK(s.guidance.arrived&&!s.guidance.off_route&&s.remaining_m==0&&s.remaining_s==0&&s.next_maneuver_m==0);
    r->points[1].starts_segment=true;CHECK(!prepare_calculated_guidance(*r,d));r->points[1].starts_segment=false;
    r->maneuvers[1].point_index=3;CHECK(!prepare_calculated_guidance(*r,d));
    CalculatedGuidance off;
    off.guidance.progress.valid=true;off.guidance.progress.off_route_m=51;off.guidance.off_route=true;
    update_recalculate_offer(off,1000,true);CHECK(!off.recalculate_available);
    update_recalculate_offer(off,6000,true);CHECK(!off.recalculate_available);
    update_recalculate_offer(off,6000,true);CHECK(!off.recalculate_available);
    update_recalculate_offer(off,11000,true);CHECK(off.recalculate_available);
    off.guidance.progress.off_route_m=49;update_recalculate_offer(off,12000,true);CHECK(!off.recalculate_available&&!off.deviation_tracking);
    off.guidance.progress.off_route_m=70;update_recalculate_offer(off,13000,true);update_recalculate_offer(off,24000,true);CHECK(!off.recalculate_available);
    update_recalculate_offer(off,29000,true);update_recalculate_offer(off,34000,true);CHECK(off.recalculate_available);
    update_recalculate_offer(off,34000,false);CHECK(!off.recalculate_available);
    AutoRecalculateGate gate;
    off.guidance.progress.valid=true;off.guidance.progress.off_route_m=70;off.guidance.off_route=true;off.recalculate_available=true;
    CHECK(auto_recalculate_eligible(off,gate,0,true,true,true,false));
    CHECK(!auto_recalculate_eligible(off,gate,0,false,true,true,false));
    CHECK(!auto_recalculate_eligible(off,gate,0,true,false,true,false));
    CHECK(!auto_recalculate_eligible(off,gate,0,true,true,false,false));
    CHECK(!auto_recalculate_eligible(off,gate,0,true,true,true,true));
    gate.record(1000);
    CHECK(!auto_recalculate_eligible(off,gate,60999,true,true,true,false));
    CHECK(auto_recalculate_eligible(off,gate,61000,true,true,true,false));
    gate.record(UINT32_MAX-1000);
    CHECK(!gate.ready(1000));CHECK(gate.ready(60000));
    off.guidance.arrived=true;CHECK(!auto_recalculate_eligible(off,gate,60000,true,true,true,false));
    std::free(r);return 0;
}
