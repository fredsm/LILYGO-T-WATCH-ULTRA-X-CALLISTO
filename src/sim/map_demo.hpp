#pragma once
#include "map_playback.hpp"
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
    constexpr char graph[]="/maps/index/routing/simulator-demo.rg1";
    auto put=[](uint8_t* b,uint32_t v){for(unsigned i=0;i<4;++i)b[i]=uint8_t(v>>(8*i));};
    if(!SD.exists(graph)){
        uint8_t header[32]{},data[120]{};unsigned edge=0;
        for(unsigned i=0;i<4;++i){
            put(data+i*12,uint32_t(p[i].lat_e7));put(data+i*12+4,uint32_t(p[i].lon_e7));put(data+i*12+8,edge);
            for(unsigned j=0;j<4;++j)if(i+1==j||j+1==i){
                auto* b=data+48+edge++*12;put(b,j);
                put(b+4,uint32_t(std::ceil(maps::route_distance(maps::route_coordinate(p[i]),maps::route_coordinate(p[j]))*100)));
                put(b+8,maps::graph_profile_mask|maps::graph_trail);
            }
        }
        std::memcpy(header,"RGR1",4);put(header+4,1);put(header+8,4);put(header+12,6);put(header+20,12);put(header+24,12);
        uint32_t hash=2166136261u;for(auto b:data)hash=(hash^b)*16777619u;put(header+16,hash);
        SD.mkdir("/maps");SD.mkdir("/maps/index");SD.mkdir("/maps/index/routing");
        auto f=SD.open(graph,FILE_WRITE);if(!f||f.write(header,sizeof(header))!=sizeof(header)||f.write(data,sizeof(data))!=sizeof(data))return false;f.close();
    }
    if(!SD.exists("/map/simulator-demo.gpx")){
        SD.mkdir("/map");
        auto f=SD.open("/map/simulator-demo.gpx",FILE_WRITE);
        const char* gpx="<gpx version=\"1.1\"><trk><name>Synthetic demo trail</name><trkseg><trkpt lat=\"35\" lon=\"-80\"/><trkpt lat=\"35.001\" lon=\"-80\"/><trkpt lat=\"35.001\" lon=\"-79.998\"/><trkpt lat=\"35.002\" lon=\"-79.998\"/></trkseg></trk></gpx>";
        if(!f||f.print(gpx)!=std::strlen(gpx))return false;f.close();
    }
    if(!SD.exists("/maps/routes/simulator-demo.route")){
        std::unique_ptr<maps::CalculatedRoute,decltype(&std::free)> r(maps::allocate_calculated_route(),&std::free);
        maps::RoutingGraph g;maps::RoutingRequest q;q.id=1;q.origin.point=p[0];q.destination.point=p[3];
        if(!r||maps::load_routing_graph(graph,g)!=maps::GraphStatus::Ready||maps::calculate_native_route(g,q,*r)!=maps::RoutingStatus::Ready||maps::save_named_route("simulator-demo",*r)!=maps::RoutingStatus::Ready)return false;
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
