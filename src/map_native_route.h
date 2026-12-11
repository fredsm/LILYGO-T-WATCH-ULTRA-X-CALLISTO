#pragma once
#include "map_routing.h"
#include "map_routing_graph.h"
namespace maps {
// Worker-only, graph must remain immutable. No network or UI calls.
// On failure count/maneuver_count remain zero; caller owns output.
RoutingStatus calculate_native_route(const RoutingGraph&,const RoutingRequest&,CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
RoutingStatus calculate_native_route_file(const char*,const RoutingRequest&,CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
}
