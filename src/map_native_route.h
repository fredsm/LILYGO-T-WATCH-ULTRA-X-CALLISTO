#pragma once
#include "map_routing_graph.h"
namespace maps {
// Worker-only. Caller holds StorageAccess for the entire operation.
RoutingStatus calculate_native_route_file(const char*,const RoutingRequest&,CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
}
