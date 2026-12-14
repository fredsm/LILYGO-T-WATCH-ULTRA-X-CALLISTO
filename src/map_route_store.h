#pragma once
#include "map_routing.h"
namespace maps {
constexpr char saved_route_path[]="/maps/routes/last.route";
// Storage worker only, caller holds StorageAccess. Explicit local plaintext
// snapshot; no credential, provider URL, name or automatic background save.
bool save_last_route(const CalculatedRoute&);
RoutingStatus load_last_route(CalculatedRoute&);
bool delete_last_route();
// Named route files use canonical lowercase IDs, with spaces normalized to
// hyphens by the UI. "last" is reserved for the legacy slot.
constexpr unsigned named_route_name_max=48,named_route_limit=64;
struct NamedRouteEntry {char name[named_route_name_max+1]{};};
struct NamedRouteList {NamedRouteEntry entries[named_route_limit]{};unsigned count=0;bool truncated=false;};
bool valid_named_route(const char*);
RoutingStatus list_named_routes(NamedRouteList&,RoutingCancel=nullptr,void* context=nullptr);
RoutingStatus save_named_route(const char*,const CalculatedRoute&,bool replace=false);
RoutingStatus load_named_route(const char*,CalculatedRoute&);
RoutingStatus delete_named_route(const char*);
RoutingStatus rename_named_route(const char* from,const char* to);
// Bounded native search across discovered regional graphs, one open file with bounded page and cell caches.
RoutingStatus calculate_discovered_route(const RoutingRequest&,CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
}
