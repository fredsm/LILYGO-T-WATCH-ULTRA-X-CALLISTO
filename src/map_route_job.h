#pragma once
#include "map_route_store.h"
namespace maps {
// UI-owned session; native runs in storage FIFO, delegated in network worker.
// A cancelled request must drain before another starts.
bool route_job_start_native(const char* graph_path,const RoutingRequest&);
bool route_job_start_auto(const RoutingRequest&,bool allow_delegated);
enum class RouteStoreAction:uint8_t {Save,Load,Delete,List,Rename};
bool route_job_start_store(RouteStoreAction,const CalculatedRoute* route=nullptr);
// Same single-flight worker as calculation and legacy storage. Names and
// route snapshots are copied at admission; no caller memory retained.
// List is transferred to caller on successful poll (free-compatible).
bool route_job_start_named(RouteStoreAction,const char* name=nullptr,const CalculatedRoute* route=nullptr,const char* new_name=nullptr,bool replace=false);
bool route_job_poll(RoutingStatus&,CalculatedRoute*&,NamedRouteList*&);
bool route_job_start_delegated(const RoutingRequest&);
bool route_job_pending();
void route_job_cancel();
bool route_job_poll(RoutingStatus&,CalculatedRoute*&);
}
