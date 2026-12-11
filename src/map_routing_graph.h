#pragma once
#include "map_route.h"
namespace maps {
// Versioned little-endian directed CSR graph; no native struct serialization.
constexpr char routing_graph_root[]="/maps/index/routing";
constexpr unsigned graph_node_limit=50000, graph_edge_limit=150000;
constexpr uint32_t graph_profile_mask=15, graph_highway=16, graph_trail=32, graph_flag_mask=63;
struct GraphNode { int32_t lat_e7,lon_e7; uint32_t first_edge; };
struct GraphEdge { uint32_t target,distance_cm,flags; };
struct RoutingGraph {
    GraphNode* nodes=nullptr;
    GraphEdge* edges=nullptr;
    unsigned node_count=0,edge_count=0;
    RoutingGraph()=default;
    RoutingGraph(const RoutingGraph&)=delete;
    RoutingGraph& operator=(const RoutingGraph&)=delete;
    ~RoutingGraph();
    void clear();
    unsigned edge_end(unsigned node) const;
};
enum class GraphStatus:uint8_t {Ready,Unavailable,Invalid,Limit,Cancelled};
using GraphCancel=bool(*)(void*);
bool valid_routing_graph_path(const char*);
 // Storage worker only, caller holds StorageAccess. Failure leaves output empty.
GraphStatus load_routing_graph(const char*,RoutingGraph&,GraphCancel=nullptr,void* context=nullptr);
}
