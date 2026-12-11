#include "../../src/map_routing_graph.h"
#include "../../src/map_native_route.h"
#include "../../src/map_route_job.h"
#include "../../src/map_route_store.h"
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
    put(data+12,200000);put(data+20,1);put(data+24,1);put(data+28,230000);put(data+32,3);
    auto write=[&](bool checksum){if(checksum){uint32_t sum=2166136261u;for(auto b:data)sum=(sum^b)*16777619u;put(h+16,sum);}auto f=SD.open(path,FILE_WRITE);if(!f)return false;bool ok=f.write(h,sizeof(h))==sizeof(h)&&f.write(data,sizeof(data))==sizeof(data);f.close();return ok;};
    CHECK(write(true));RoutingGraph graph;
    CHECK(load_routing_graph(path,graph)==GraphStatus::Ready);CHECK(graph.node_count==2&&graph.edge_count==1&&graph.edge_end(0)==1&&graph.edge_end(1)==1&&graph.edges[0].target==1);
    auto* route=allocate_calculated_route();CHECK(route);
    RoutingRequest q;q.id=1;CHECK(route_point(0,0,q.origin.point)&&route_point(0.02,0,q.destination.point));
    CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::Ready&&route->count==2&&route->distance_m==2300&&route->duration_s==2073);
    CHECK(route->maneuver_count==2&&route->maneuvers[0].type==ManeuverType::Start&&route->maneuvers[1].type==ManeuverType::Arrive);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::NoRoute&&!route->count);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route(graph,q,*route,[](void*){return true;})==RoutingStatus::Cancelled&&!route->count);
    q.profile=TravelProfile::Cycling;CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::NoRoute&&!route->count);
    q.profile=TravelProfile::Hiking;graph.edges[0].flags=1|graph_highway;q.avoid_highways=true;
    CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::NoRoute&&!route->count);
    q.avoid_highways=false;CHECK(calculate_native_route(graph,q,*route)==RoutingStatus::Ready&&route->distance_m==2300);
    RoutingGraph choices;choices.node_count=3;choices.edge_count=3;
    choices.nodes=static_cast<GraphNode*>(storage_allocate(1024));choices.edges=static_cast<GraphEdge*>(storage_allocate(1024));CHECK(choices.nodes&&choices.edges);
    choices.nodes[0]={0,0,0};choices.nodes[1]={100000,100000,2};choices.nodes[2]={200000,0,3};
    choices.edges[0]={2,230000,1};choices.edges[1]={1,130000,1|graph_trail};choices.edges[2]={2,130000,1|graph_trail};
    q.prefer_trails=false;CHECK(calculate_native_route(choices,q,*route)==RoutingStatus::Ready&&route->count==2&&route->distance_m==2300);
    q.prefer_trails=true;CHECK(calculate_native_route(choices,q,*route)==RoutingStatus::Ready&&route->count==3&&route->distance_m==2600);
    q.max_points=2;CHECK(calculate_native_route(choices,q,*route)==RoutingStatus::Limit&&!route->count);q.max_points=routing_point_limit;
    std::free(route);
    CHECK(route_job_start_native(path,q));CHECK(route_job_pending());CHECK(!route_job_start_native(path,q));
    RoutingStatus status;CalculatedRoute* result=nullptr;CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result);std::free(result);
    storage_sim_defer(true);CHECK(route_job_start_native(path,q));route_job_cancel();CHECK(storage_sim_pump());CHECK(route_job_poll(status,result)&&status==RoutingStatus::Cancelled&&!result);storage_sim_defer(false);
    storage_sim_defer(true);CHECK(route_job_start_auto(q,false));CHECK(route_job_pending());CHECK(storage_sim_pump());CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result);storage_sim_defer(false);
    CHECK(save_last_route(*result));
    CHECK(!valid_named_route("../escape")&&!valid_named_route("last")&&!valid_named_route("Home")&&!valid_named_route("con"));
    CHECK(valid_named_route("morning-walk"));
    CHECK(route_job_start_named(RouteStoreAction::Save,"morning-walk",result));
    CHECK(!route_job_start_named(RouteStoreAction::List));
    CalculatedRoute* original=result;result=nullptr;
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_named(RouteStoreAction::Save,"morning-walk",original));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Denied&&!result);
    CHECK(route_job_start_named(RouteStoreAction::Save,"evening-walk",original));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    std::free(original);
    NamedRouteList* list=nullptr;
    CHECK(route_job_start_named(RouteStoreAction::List));
    CHECK(route_job_poll(status,result,list)&&status==RoutingStatus::Ready&&!result&&list&&list->count==2);
    CHECK(!std::strcmp(list->entries[0].name,"evening-walk")&&!std::strcmp(list->entries[1].name,"morning-walk"));std::free(list);list=nullptr;
    CHECK(route_job_start_named(RouteStoreAction::Rename,"morning-walk",nullptr,"evening-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Denied&&!result);
    CHECK(route_job_start_named(RouteStoreAction::Rename,"morning-walk",nullptr,"weekend-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_named(RouteStoreAction::Load,"weekend-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result&&result->maneuver_count==2);std::free(result);result=nullptr;
    storage_sim_defer(true);CHECK(route_job_start_named(RouteStoreAction::Delete,"weekend-walk"));route_job_cancel();
    CHECK(storage_sim_pump());CHECK(route_job_poll(status,result)&&status==RoutingStatus::Cancelled&&!result);storage_sim_defer(false);
    CHECK(route_job_start_named(RouteStoreAction::Load,"weekend-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result);std::free(result);result=nullptr;
    CHECK(route_job_start_named(RouteStoreAction::Delete,"weekend-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_named(RouteStoreAction::Delete,"evening-walk"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_named(RouteStoreAction::List));
    CHECK(route_job_poll(status,result,list)&&status==RoutingStatus::Ready&&list&&list->count==0);std::free(list);list=nullptr;
    CHECK(route_job_start_store(RouteStoreAction::Load));CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result&&result->distance_m==2300&&result->maneuver_count==2&&result->maneuvers[1].type==ManeuverType::Arrive);
    CHECK(route_job_start_store(RouteStoreAction::Save,result));std::free(result);CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_store(RouteStoreAction::Delete));CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&!result);
    CHECK(route_job_start_store(RouteStoreAction::Load));CHECK(route_job_poll(status,result)&&status==RoutingStatus::Unavailable&&!result);
    CHECK(load_routing_graph(path,graph,[](void*){return true;})==GraphStatus::Cancelled&&!graph.nodes);
    data[28]^=1;CHECK(write(false));CHECK(load_routing_graph(path,graph)==GraphStatus::Invalid&&!graph.nodes);
    put(data+24,2);CHECK(write(true));CHECK(load_routing_graph(path,graph)==GraphStatus::Invalid&&!graph.edges);
    return 0;
}
