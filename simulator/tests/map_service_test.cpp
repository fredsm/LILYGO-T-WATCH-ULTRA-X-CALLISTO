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
    MapPresentation p;CHECK(valid_map_presentation(p));
    MapServiceMarker m;CHECK(route_point(35,-80,m.point));p.markers=&m;p.marker_count=1;CHECK(valid_map_presentation(p));
    p.marker_count=service_marker_limit+1;CHECK(!valid_map_presentation(p));p.marker_count=1;
    m.label[0]='\n';CHECK(!valid_map_presentation(p));m.label[0]=0;
    RoutePoint line[2]{};p.line=line;p.line_count=2;CHECK(valid_map_presentation(p));p.line_count=1;CHECK(!valid_map_presentation(p));
    p.line_count=2;line[1].lon_e7=1800000001;CHECK(!valid_map_presentation(p));
    MapNavigationRequest nav;CHECK(!valid_map_navigation(nav));nav.launch.intent=MapIntent::Navigate;CHECK(valid_map_navigation(nav));
    nav.mode=MapNavigationMode::CalculateOffline;CHECK(valid_map_navigation(nav));nav.profile=TravelProfile(255);CHECK(!valid_map_navigation(nav));
    nav.profile=TravelProfile::Walking;nav.mode=MapNavigationMode(255);CHECK(!valid_map_navigation(nav));
    Scope history;clear_collections(history);CHECK(!valid_history_selection(MapCaller::TrackLogger,history));
    CHECK(set_collection(history,"/maps/mapsdata/Tracks/one.gpx",true));
    CHECK(set_collection(history,"/maps/mapsdata/Tracks/two.gpx",true));
    CHECK(valid_history_selection(MapCaller::TrackLogger,history)&&!valid_history_selection(MapCaller::Waypoints,history));
    CHECK(set_collection(history,"/maps/mapsdata/Tracks",true)&&!valid_history_selection(MapCaller::TrackLogger,history));
    clear_collections(history);CHECK(set_collection(history,"/maps/mapsdata/Waypoints/Hike.csv",true));
    CHECK(valid_history_selection(MapCaller::Waypoints,history)&&!valid_history_selection(MapCaller::GpsTools,history));
    clear_collections(history);CHECK(!valid_history_selection(MapCaller::CarFinder,history));
    CHECK(set_collection(history,"/maps/mapsdata/car_location_history/2024-01-0000.csv",true));
    CHECK(valid_history_selection(MapCaller::CarFinder,history)&&!valid_history_selection(MapCaller::TrackLogger,history)&&!valid_history_selection(MapCaller::Waypoints,history));
    CHECK(set_collection(history,"/maps/mapsdata/car_location_history/undated-0001.csv",true)&&valid_history_selection(MapCaller::CarFinder,history));
    CHECK(set_collection(history,"/maps/mapsdata/car_location_history",true)&&!valid_history_selection(MapCaller::CarFinder,history));
    clear_collections(history);CHECK(set_collection(history,"/maps/mapsdata/car_location_history/2024-13-0000.csv",true)&&!valid_history_selection(MapCaller::CarFinder,history));
    clear_collections(history);CHECK(set_collection(history,"/maps/mapsdata/car_location_history/nested/2024-01-0000.csv",true)&&!valid_history_selection(MapCaller::CarFinder,history));
    return 0;
}
