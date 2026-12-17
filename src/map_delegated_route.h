#pragma once
#include "map_routing.h"
#include "map_auth.h"
namespace maps {
enum class RouteProtocol:uint8_t {Callisto,Valhalla};
struct DelegatedRouteConfig{
    uint8_t version=2,enabled=0,allow_http=0;
    RouteProtocol protocol=RouteProtocol::Callisto; // occupies former padding; v1 ignores it
    uint16_t timeout_s=30;
    char url[256]{};
    MapAuth auth{};
};
static_assert(offsetof(DelegatedRouteConfig,timeout_s)==4,"Legacy routing configuration layout");
RouteProtocol delegated_route_protocol(const DelegatedRouteConfig&);
const char* route_protocol_name(RouteProtocol);
bool valid_map_service_endpoint(const char*,bool allow_http,const MapAuth&);
bool valid_delegated_route_config(const DelegatedRouteConfig&);
bool load_delegated_route_config(DelegatedRouteConfig&);
bool save_delegated_route_config(const DelegatedRouteConfig&);
// UI task only. One outstanding request; poll transfers PSRAM route ownership
// to caller (free). Cancellation discards unpublished and completed results.
bool delegated_route_start(const DelegatedRouteConfig&,const RoutingRequest&);
bool delegated_route_pending();
void delegated_route_cancel();
bool delegated_route_poll(RoutingStatus&,CalculatedRoute*&);
#ifdef TWATCH_SIMULATOR
bool delegated_route_sim_complete(const char* json,size_t size);
#endif
}
