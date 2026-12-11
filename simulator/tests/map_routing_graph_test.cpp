#include "../../src/map_routing_graph.h"
#include "../../src/map_native_route.h"
#include <cstdlib>
#include <utility>
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
static void put(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(8*i));}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    const char* path="/maps/index/routing/test.rg1";
    CHECK(valid_routing_graph_path(path));CHECK(!valid_routing_graph_path("/maps/index/routing/../test.rg1"));
    uint8_t h[32]{},data[36]{};std::memcpy(h,"RGR1",4);
    put(h+4,1);put(h+8,2);put(h+12,1);put(h+20,12);put(h+24,12);
    put(data+12,10000);put(data+20,1);put(data+24,1);put(data+28,12000);put(data+32,3);
    auto write=[&](bool checksum){if(checksum){uint32_t sum=2166136261u;for(auto b:data)sum=(sum^b)*16777619u;put(h+16,sum);}auto f=SD.open(path,FILE_WRITE);if(!f)return false;bool ok=f.write(h,sizeof(h))==sizeof(h)&&f.write(data,sizeof(data))==sizeof(data);f.close();return ok;};
    CHECK(write(true));RoutingGraph graph;
    CHECK(load_routing_graph(path,graph)==GraphStatus::Ready);CHECK(graph.node_count==2&&graph.edge_count==1&&graph.edge_end(0)==1&&graph.edge_end(1)==1&&graph.edges[0].target==1);
    auto* route=allocate_calculated_route();CHECK(route);
    RoutingRequest q;q.id=1;CHECK(route_point(0,0,q.origin.point)&&route_point(0.001,0,q.destination.point));
    CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::Ready&&route->count==2&&route->distance_m==120);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::NoRoute&&!route->count);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route(graph,q,*route,[](void*){return true;})==RoutingStatus::Cancelled&&!route->count);
    std::free(route);
    CHECK(load_routing_graph(path,graph,[](void*){return true;})==GraphStatus::Cancelled&&!graph.nodes);
    data[28]^=1;CHECK(write(false));CHECK(load_routing_graph(path,graph)==GraphStatus::Invalid&&!graph.nodes);
    put(data+24,2);CHECK(write(true));CHECK(load_routing_graph(path,graph)==GraphStatus::Invalid&&!graph.edges);
    return 0;
}
