#include "map_service.h"
#include <cstring>
namespace maps {
bool valid_map_launch(const MapLaunchRequest& q){
    if(unsigned(q.intent)>unsigned(MapIntent::Navigate)||unsigned(q.caller)>unsigned(MapCaller::Observation))return false;
    if(q.intent==MapIntent::Open)return true;
    return !q.location.starts_segment&&q.location.lat_e7>=-900000000&&q.location.lat_e7<=900000000&&q.location.lon_e7>=-1800000000&&q.location.lon_e7<=1800000000;
}
bool valid_map_presentation(const MapPresentation& p){
    if(p.marker_count>service_marker_limit||p.line_count>service_line_limit||p.line_count==1||(p.marker_count&&!p.markers)||(p.line_count&&!p.line))return false;
    auto valid=[](const RoutePoint& x){return x.lat_e7>=-900000000&&x.lat_e7<=900000000&&x.lon_e7>=-1800000000&&x.lon_e7<=1800000000;};
    for(unsigned i=0;i<p.marker_count;++i){
        auto& m=p.markers[i];if(!valid(m.point)||m.point.starts_segment||!std::memchr(m.label,0,sizeof(m.label)))return false;
        for(const char* s=m.label;*s;++s)if(static_cast<unsigned char>(*s)<32||*s==127)return false;
    }
    for(unsigned i=0;i<p.line_count;++i)if(!valid(p.line[i]))return false;
    return true;
}
bool valid_map_navigation(const MapNavigationRequest& q){
    return valid_map_launch(q.launch)&&q.launch.intent==MapIntent::Navigate&&unsigned(q.mode)<=unsigned(MapNavigationMode::CalculateOffline)&&unsigned(q.profile)<=unsigned(TravelProfile::Driving);
}
const char* map_service_status_name(MapServiceStatus s){
    switch(s){case MapServiceStatus::Ready:return "Ready";case MapServiceStatus::Invalid:return "Invalid";case MapServiceStatus::Denied:return "Denied";case MapServiceStatus::Busy:return "Busy";case MapServiceStatus::Unavailable:return "Unavailable";default:return "Unknown";}
}
}
