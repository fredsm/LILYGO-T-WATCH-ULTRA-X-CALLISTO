#include "../../src/sim/map_demo.hpp"
#include "../../src/map_calculated_guidance.h"
#include <cstdio>
#include <cmath>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    CHECK(sim::seed_map_demo());
    CHECK(sim::map_playback.ready()&&!sim::map_playback.running());
    CHECK(SD.exists("/map/simulator-demo.gpx"));
    auto* r=maps::allocate_calculated_route();CHECK(r);
    {StorageAccess lease;CHECK(bool(lease));CHECK(maps::load_named_route("simulator-demo",*r)==maps::RoutingStatus::Ready);}
    CHECK(r->count==4&&r->maneuver_count>=3);
    std::vector<float> distances(r->count);CHECK(maps::prepare_calculated_guidance(*r,distances.data()));
    maps::CalculatedGuidance g;
    auto update=[&](){return maps::update_calculated_guidance(g,*r,distances.data(),{sim::hardware.gps_lat,sim::hardware.gps_lon});};
    CHECK(update()&&!g.guidance.arrived);
    sim::map_playback.set_speed(36);sim::map_playback.toggle();
    sim::map_playback.tick(1000);CHECK(sim::hardware.gps_lat>35&&sim::hardware.gps_speed==36);
    double lat=sim::hardware.gps_lat;sim::hardware.gps_fix=false;sim::map_playback.tick(5000);CHECK(sim::hardware.gps_lat==lat&&!sim::hardware.gps_speed);
    sim::hardware.gps_fix=true;sim::hardware.satellites=3;sim::map_playback.tick(1000);CHECK(sim::hardware.gps_lat==lat);
    sim::hardware.satellites=8;sim::map_playback.tick(1000);CHECK(sim::hardware.gps_lat>lat);
    sim::map_playback.reset();sim::move_gps(0,-100);CHECK(!sim::map_playback.running());
    for(unsigned i=0;i<3;++i)CHECK(update());CHECK(g.guidance.off_route);
    maps::update_recalculate_offer(g,1000,true);maps::update_recalculate_offer(g,6000,true);maps::update_recalculate_offer(g,11000,true);
    CHECK(g.recalculate_available);maps::update_recalculate_offer(g,11000,false);CHECK(!g.recalculate_available);
    sim::map_playback.reset();g=maps::CalculatedGuidance{};sim::map_playback.toggle();
    for(unsigned i=0;i<80&&sim::map_playback.running();++i){sim::map_playback.tick(1000);CHECK(update());}
    CHECK(!sim::map_playback.running()&&g.guidance.arrived);
    std::free(r);
    maps::RoutePoint bad[2]{};bad[1].starts_segment=true;CHECK(!sim::map_playback.load(bad,2));
    return 0;
}
