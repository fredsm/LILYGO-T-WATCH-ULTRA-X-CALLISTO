#pragma once
#include "map_routing.h"
namespace maps {
// UI-owned session; native runs in storage FIFO, delegated in network worker.
// A cancelled request must drain before another starts.
bool route_job_start_native(const char* graph_path,const RoutingRequest&);
bool route_job_start_delegated(const RoutingRequest&);
bool route_job_pending();
void route_job_cancel();
bool route_job_poll(RoutingStatus&,CalculatedRoute*&);
}
