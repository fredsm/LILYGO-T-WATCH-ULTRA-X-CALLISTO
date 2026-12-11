#pragma once
#include "map_routing.h"
namespace maps {
constexpr char saved_route_path[]="/maps/routes/last.route";
// Storage worker only, caller holds StorageAccess. Explicit local plaintext
// snapshot; no credential, provider URL, name or automatic background save.
bool save_last_route(const CalculatedRoute&);
RoutingStatus load_last_route(CalculatedRoute&);
bool delete_last_route();
// Bounded native search across discovered regional graphs, one graph in RAM.
RoutingStatus calculate_discovered_route(const RoutingRequest&,CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
}
