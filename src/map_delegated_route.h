#pragma once
#include "map_routing.h"
#include "map_auth.h"
namespace maps {
struct DelegatedRouteConfig{
    uint8_t version=1,enabled=0,allow_http=0;
    uint16_t timeout_s=30;
    char url[256]{};
    MapAuth auth{};
};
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
