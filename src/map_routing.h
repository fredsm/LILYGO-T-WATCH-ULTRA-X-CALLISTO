#pragma once
#include "map_saved_places.h"
namespace maps {
constexpr unsigned routing_via_limit=8,routing_point_limit=4096,routing_maneuver_limit=256;
constexpr size_t routing_response_limit=256*1024;
enum class TravelProfile:uint8_t{Hiking,Walking,Cycling,Driving};
enum class RouteEngine:uint8_t{Native,Delegated,Online};
enum class RoutingStatus:uint8_t{Idle,Working,Ready,NoRoute,Invalid,Unavailable,Cancelled,Timeout,Limit,Transport,Denied};
enum class ManeuverType:uint8_t{Start,Continue,Left,Right,SlightLeft,SlightRight,UTurn,Roundabout,Arrive};
struct RoutingRequest{
    uint32_t id=0;TravelProfile profile=TravelProfile::Hiking;
    GeographicLocation origin{},destination{},via[routing_via_limit]{};
    unsigned via_count=0,max_points=routing_point_limit;
    bool avoid_highways=false,prefer_trails=true;
};
struct Maneuver{uint16_t point_index=0;ManeuverType type=ManeuverType::Continue;char instruction[96]{};};
struct CalculatedRoute{
    uint32_t request_id=0,distance_m=0,duration_s=0;
    RouteEngine engine=RouteEngine::Native;TravelProfile profile=TravelProfile::Hiking;
    unsigned count=0,maneuver_count=0;
    RoutePoint points[routing_point_limit]{};
    Maneuver maneuvers[routing_maneuver_limit]{};
};
using RoutingCancel=bool(*)(void*);
using RoutingCalculate=RoutingStatus(*)(const RoutingRequest&,CalculatedRoute&,RoutingCancel,void*);
bool valid_routing_request(const RoutingRequest&);
bool valid_calculated_route(const RoutingRequest&,const CalculatedRoute&);
CalculatedRoute* allocate_calculated_route();
const char* travel_profile_name(TravelProfile);
const char* routing_status_name(RoutingStatus);
// Common JSON v1 contract. The request contains coordinates only, never names.
bool encode_routing_request(const RoutingRequest&,char* out,size_t cap);
bool encode_valhalla_request(const RoutingRequest&,char* out,size_t cap);
RoutingStatus decode_valhalla_response(const RoutingRequest&,const char*,size_t,CalculatedRoute&);
RoutingStatus decode_routing_response(const RoutingRequest&,const char* data,size_t size,CalculatedRoute&);
}
