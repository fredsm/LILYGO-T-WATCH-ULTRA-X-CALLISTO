#include "map_service.h"
namespace maps {
bool valid_map_launch(const MapLaunchRequest& q){
    if(unsigned(q.intent)>unsigned(MapIntent::Navigate)||unsigned(q.caller)>unsigned(MapCaller::Observation))return false;
    if(q.intent==MapIntent::Open)return true;
    return !q.location.starts_segment&&q.location.lat_e7>=-900000000&&q.location.lat_e7<=900000000&&q.location.lon_e7>=-1800000000&&q.location.lon_e7<=1800000000;
}
const char* map_service_status_name(MapServiceStatus s){
    switch(s){case MapServiceStatus::Ready:return "Ready";case MapServiceStatus::Invalid:return "Invalid";case MapServiceStatus::Denied:return "Denied";case MapServiceStatus::Busy:return "Busy";case MapServiceStatus::Unavailable:return "Unavailable";default:return "Unknown";}
}
}
