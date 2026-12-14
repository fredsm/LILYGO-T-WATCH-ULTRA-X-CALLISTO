#include "../../src/map_routing_graph.h"
#include "../../src/map_native_route.h"
#include "../../src/map_route_job.h"
#include "../../src/map_route_store.h"
#include <cstdlib>
#include <utility>
#include "../../src/storage_manager.h"
#include "SD.h"
#include "rg2_fixtures.hpp"
#include <vector>
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    const char* path="/maps/index/routing/test.rg2";
    CHECK(valid_routing_graph_path(path));CHECK(!valid_routing_graph_path("/maps/index/routing/../test.rg2"));
    CHECK(!valid_routing_graph_path("/maps/index/routing/test.rg1"));
    auto write=[&](const auto& bytes,int corrupt=-1){
        std::vector<uint8_t> data(bytes,bytes+sizeof(bytes));
        if(corrupt>=0)data.at(corrupt)^=1;
        auto f=SD.open(path,FILE_WRITE);if(!f)return false;
        bool ok=f.write(data.data(),data.size())==data.size();f.close();return ok;
    };
    CHECK(write(rg2_fixture::simple));
    auto* route=allocate_calculated_route();CHECK(route);
    RoutingRequest q;q.id=1;CHECK(route_point(0,0,q.origin.point)&&route_point(0.02,0,q.destination.point));
    CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->count==2&&route->distance_m==2300&&route->duration_s==2073);
    CHECK(route->maneuver_count==2&&route->maneuvers[0].type==ManeuverType::Start&&route->maneuvers[1].type==ManeuverType::Arrive);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::NoRoute&&!route->count);
    std::swap(q.origin,q.destination);CHECK(calculate_native_route_file(path,q,*route,[](void*){return true;})==RoutingStatus::Cancelled&&!route->count);
    q.profile=TravelProfile::Cycling;CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::NoRoute&&!route->count);
    q.profile=TravelProfile::Hiking;q.avoid_highways=true;
    CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::NoRoute&&!route->count);
    q.avoid_highways=false;CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->distance_m==2300);
    CHECK(write(rg2_fixture::choices));
    q.prefer_trails=false;CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->count==2&&route->distance_m==2300);
    q.prefer_trails=true;CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->count==3&&route->distance_m==2600);
    CHECK(route->maneuver_count==3&&std::strstr(route->maneuvers[1].instruction,"Test Street"));
    q.max_points=2;CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Limit&&!route->count);q.max_points=routing_point_limit;
    CHECK(write(rg2_fixture::chain));
    CHECK(route_point(0.383,0,q.destination.point));
    for(unsigned profile=0;profile<4;++profile){
        q.profile=TravelProfile(profile);
        CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready);
        CHECK(route->count==384&&route->distance_m==42589);
        for(unsigned i=0;i<384;++i)CHECK(route->points[i].lat_e7==int(i*10000));
    }
    q.profile=TravelProfile::Hiking;
    q.via_count=1;CHECK(route_point(0.201,0,q.via[0].point));
    CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->count==384);
    q.via_count=0;
    unsigned polls=0;
    CHECK(calculate_native_route_file(path,q,*route,[](void* n){return ++*static_cast<unsigned*>(n)>40;},&polls)==RoutingStatus::Cancelled&&!route->count);
    // The last cell is damaged. A nearby trip must never load that cell.
    CHECK(write(rg2_fixture::chain,sizeof(rg2_fixture::chain)-1));
    CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Invalid&&!route->count);
    CHECK(route_point(0.02,0,q.destination.point));
    CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Ready&&route->count==21);
    for(int offset:{0,4096,8192}){
        CHECK(write(rg2_fixture::simple,offset));
        CHECK(calculate_native_route_file(path,q,*route)==RoutingStatus::Invalid&&!route->count);
    }
    CHECK(write(rg2_fixture::simple));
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
    return 0;
}
