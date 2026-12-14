#pragma once
#include "map_playback.hpp"
#include "rg2_fixtures.hpp"
#include "mock/SD.h"
#include "../map_routing_graph.h"
#include "../map_native_route.h"
#include "../map_route_store.h"
#include "../map_saved_places.h"
#include "../storage_manager.h"
#include <memory>
#include <cstdlib>
namespace sim {
bool seed_map_demo_tiles();
// Explicit synthetic fixture, not a real-world map or navigation route.
inline bool seed_map_demo(){
    StorageAccess lease;if(!lease)return false;
    maps::RoutePoint p[4];
    if(!maps::route_point(35,-80,p[0])||!maps::route_point(35.001,-80,p[1])||!maps::route_point(35.001,-79.998,p[2])||!maps::route_point(35.002,-79.998,p[3]))return false;
    constexpr char graph[]="/maps/index/routing/simulator-demo.rg2";
    if(!SD.exists(graph)){
        SD.mkdir("/maps");SD.mkdir("/maps/index");SD.mkdir("/maps/index/routing");
        auto f=SD.open(graph,FILE_WRITE);
        if(!f||f.write(rg2_fixture::demo,sizeof(rg2_fixture::demo))!=sizeof(rg2_fixture::demo))return false;
        f.close();
    }
    if(!SD.exists("/map/simulator-demo.gpx")){
        SD.mkdir("/map");
        auto f=SD.open("/map/simulator-demo.gpx",FILE_WRITE);
        const char* gpx="<gpx version=\"1.1\"><trk><name>Synthetic demo trail</name><trkseg><trkpt lat=\"35\" lon=\"-80\"/><trkpt lat=\"35.001\" lon=\"-80\"/><trkpt lat=\"35.001\" lon=\"-79.998\"/><trkpt lat=\"35.002\" lon=\"-79.998\"/></trkseg></trk></gpx>";
        if(!f||f.print(gpx)!=std::strlen(gpx))return false;f.close();
    }
    if(!SD.exists("/maps/routes/simulator-demo.route")){
        std::unique_ptr<maps::CalculatedRoute,decltype(&std::free)> r(maps::allocate_calculated_route(),&std::free);
        maps::RoutingRequest q;q.id=1;q.origin.point=p[0];q.destination.point=p[3];
        if(!r||maps::calculate_native_route_file(graph,q,*r)!=maps::RoutingStatus::Ready||maps::save_named_route("simulator-demo",*r)!=maps::RoutingStatus::Ready)return false;
    }
    std::unique_ptr<maps::SavedPlaces,decltype(&std::free)> places(maps::allocate_saved_places(),&std::free);
    if(!places)return false;
    auto status=maps::load_saved_places(*places);
    if(status==maps::PlacesStatus::Empty){
        for(unsigned i:{0u,3u}){
            maps::SavedPlace place;place.lat_e7=p[i].lat_e7;place.lon_e7=p[i].lon_e7;
            std::strcpy(place.name,i?"Demo Finish":"Demo Start");
            if(maps::put_saved_place(*places,place)!=maps::PlacesStatus::Ready)return false;
        }
        if(maps::save_saved_places(*places)!=maps::PlacesStatus::Ready)return false;
    }else if(status!=maps::PlacesStatus::Ready&&status!=maps::PlacesStatus::Recovered)return false;
    return seed_map_demo_tiles()&&map_playback.load(p,4);
}
}
