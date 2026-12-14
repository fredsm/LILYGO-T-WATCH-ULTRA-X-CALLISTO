#pragma once
#include "map_routing.h"
namespace maps {
constexpr char routing_graph_root[]="/maps/index/routing";
constexpr uint32_t graph_profile_mask=15, graph_highway=16, graph_trail=32;
bool valid_routing_graph_path(const char*);

// RG2 address = spatial directory index : 23 bits | node slot : 9 bits.
namespace rg2 {
inline uint32_t read32(const uint8_t* p){
    return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
}
inline unsigned read16(const uint8_t* p){return p[0]|(unsigned(p[1])<<8);}
struct Cell {
    const uint8_t* data=nullptr;
    unsigned nodes=0,edges=0,extra=0;
    const uint8_t* node(unsigned i)const{return data+12+16*i;}
    RoutePoint point(unsigned i)const{return {int32_t(read32(node(i))),int32_t(read32(node(i)+4)),false};}
    unsigned first(unsigned i)const{return i==nodes?edges:read32(node(i)+8);}
    unsigned access(unsigned i)const{return read32(node(i)+12);}
    const uint8_t* edge(unsigned i)const{return node(nodes)+12*i;}
    const uint8_t* shortcuts()const{return edge(edges);}
};
struct Reader;
struct Graph {
    Reader* reader=nullptr;
    RoutingStatus status=RoutingStatus::Ready;
    double scale=0;
    Graph()=default;
    ~Graph();
    Graph(const Graph&)=delete;
    Graph& operator=(const Graph&)=delete;
    bool open(const char*,RoutingCancel,void*);
    bool snap(const RoutePoint&,unsigned required,const RoutingRequest&,uint32_t&);
    // Keep the cell being expanded resident while fetching its neighbours.
    bool get(uint32_t id,Cell&,const uint8_t* pinned=nullptr);
};
}
}
