#include "../../src/map_route_job.h"
#include "../../src/storage_manager.h"
#include "../../src/map_calculated_guidance.h"
#include "SD.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    std::unique_ptr<CalculatedRoute,decltype(&std::free)> route(allocate_calculated_route(),&std::free),check(allocate_calculated_route(),&std::free);
    CHECK(route&&check);
    auto& r=*route;r.request_id=1;r.count=routing_point_limit;r.maneuver_count=routing_maneuver_limit;r.distance_m=4600;r.duration_s=4200;
    for(unsigned i=0;i<r.count;++i)CHECK(route_point(0,i*0.00001,r.points[i]));
    for(unsigned i=0;i<r.maneuver_count;++i){auto& m=r.maneuvers[i];m.point_index=uint16_t(i==r.maneuver_count-1?r.count-1:i*16);m.type=i==0?ManeuverType::Start:i==r.maneuver_count-1?ManeuverType::Arrive:ManeuverType::Continue;std::strcpy(m.instruction,"Continue");}
    {
        StorageAccess lease;CHECK(bool(lease));
        CHECK(save_named_route("max-route",r)==RoutingStatus::Ready);
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Ready&&check->count==routing_point_limit&&check->maneuver_count==routing_maneuver_limit);
        CHECK(check->points[r.count-1].lon_e7==r.points[r.count-1].lon_e7);
        CHECK(save_named_route("max-route",r)==RoutingStatus::Denied);
        r.request_id=2;CHECK(save_named_route("max-route",r,true)==RoutingStatus::Ready);
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Ready&&check->request_id==2);
        // Corrupt current payload: checksum fallback must recover the previous generation.
        auto main=sim_sd_files.find("/maps/routes/max-route.route");CHECK(main!=sim_sd_files.end()&&main->second->size()>40);
        (*main->second)[40]^=1;
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Ready&&check->request_id==1);
        CHECK(SD.remove("/maps/routes/max-route.route")&&SD.rename("/maps/routes/max-route.bak","/maps/routes/max-route.tmp"));
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Ready&&check->request_id==1);
        r.request_id=3;CHECK(save_named_route("max-route",r,true)==RoutingStatus::Ready);
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Ready&&check->request_id==3);
        CHECK(delete_named_route("max-route")==RoutingStatus::Ready);
        CHECK(load_named_route("max-route",*check)==RoutingStatus::Unavailable&&!check->count);
        // Fill the bounded catalog using short routes to avoid unnecessary test cost.
        r.count=2;r.maneuver_count=0;
        char name[20];
        for(unsigned i=0;i<named_route_limit;++i){std::snprintf(name,sizeof(name),"route-%02u",i);CHECK(save_named_route(name,r)==RoutingStatus::Ready);}
        CHECK(save_named_route("overflow",r)==RoutingStatus::Limit);
        CHECK(save_named_route("route-00",r,true)==RoutingStatus::Ready);
        CHECK(rename_named_route("route-00","renamed")==RoutingStatus::Ready);
        CHECK(delete_named_route("renamed")==RoutingStatus::Ready);
        CHECK(save_named_route("overflow",r)==RoutingStatus::Ready);
    }
    RoutingStatus status;CalculatedRoute* result=nullptr;NamedRouteList* list=nullptr;
    for(unsigned i=0;i<12;++i){
        CHECK(route_job_start_named(RouteStoreAction::List));
        CHECK(route_job_poll(status,result,list)&&status==RoutingStatus::Ready&&!result&&list&&list->count==named_route_limit&&!list->truncated);
        std::free(list);list=nullptr;
        CHECK(route_job_start_named(RouteStoreAction::Load,"overflow"));
        CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result&&result->count==2);
        std::free(result);result=nullptr;
        CHECK(!route_job_pending());
    }
    storage_sim_defer(true);
    CHECK(route_job_start_named(RouteStoreAction::List));route_job_cancel();CHECK(storage_sim_pump());
    CHECK(route_job_poll(status,result,list)&&status==RoutingStatus::Cancelled&&!result&&!list);
    CHECK(!route_job_pending());
    CHECK(route_job_start_named(RouteStoreAction::Load,"overflow"));CHECK(storage_sim_pump());
    route_job_cancel();CHECK(route_job_poll(status,result,list)&&status==RoutingStatus::Cancelled&&!result&&!list);
    storage_sim_defer(false);
    CHECK(route_job_start_named(RouteStoreAction::Load,"overflow"));
    CHECK(route_job_poll(status,result)&&status==RoutingStatus::Ready&&result);std::free(result);
    CHECK(!route_job_pending());
    return 0;
}
