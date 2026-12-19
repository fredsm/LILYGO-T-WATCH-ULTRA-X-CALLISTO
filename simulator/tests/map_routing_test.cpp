#include "../../src/map_routing.h"
#include "../../src/map_delegated_route.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    RoutingRequest q;q.id=17;CHECK(route_point(35,-80,q.origin.point)&&route_point(35.01,-80.01,q.destination.point));std::strcpy(q.destination.name,"private home");
    char request[2048];CHECK(encode_routing_request(q,request,sizeof(request))&&!std::strstr(request,"private home")&&std::strstr(request,"\"request_id\":17"));
    auto* r=allocate_calculated_route();CHECK(r);
    const char* response=R"({"version":1,"request_id":17,"status":"ok","distance_m":1500,"duration_s":900,"geometry":{"type":"LineString","coordinates":[[-80,35],[-80.01,35.01]]},"maneuvers":[{"point_index":1,"type":"arrive","instruction":"Arrive"}]})";
    CHECK(decode_routing_response(q,response,std::strlen(response),*r)==RoutingStatus::Ready&&r->count==2&&r->maneuver_count==1);
    // A provider cannot silently ignore a requested intermediate stop.
    q.via_count=1;CHECK(route_point(35.10,-80.10,q.via[0].point));
    CHECK(decode_routing_response(q,response,std::strlen(response),*r)==RoutingStatus::Invalid&&!r->count);
    const char* via=R"({"version":1,"request_id":17,"status":"ok","distance_m":30000,"duration_s":3000,"geometry":{"type":"LineString","coordinates":[[-80,35],[-80.10,35.10],[-80.01,35.01]]}})";
    CHECK(decode_routing_response(q,via,std::strlen(via),*r)==RoutingStatus::Ready&&r->count==3);
    q.via_count=2;CHECK(route_point(35.20,-80.20,q.via[1].point));
    const char* wrong_order=R"({"version":1,"request_id":17,"status":"ok","distance_m":60000,"duration_s":6000,"geometry":{"type":"LineString","coordinates":[[-80,35],[-80.20,35.20],[-80.10,35.10],[-80.01,35.01]]}})";
    CHECK(decode_routing_response(q,wrong_order,std::strlen(wrong_order),*r)==RoutingStatus::Invalid&&!r->count);
    q.via_count=0;
    std::string long_instruction=response;auto offset=long_instruction.find("Arrive");CHECK(offset!=std::string::npos);
    long_instruction.replace(offset,6,std::string(94,'A')+"\xc3\xa9"+" onward");
    CHECK(decode_routing_response(q,long_instruction.data(),long_instruction.size(),*r)==RoutingStatus::Ready&&std::strlen(r->maneuvers[0].instruction)==94);
    q.id=18;CHECK(decode_routing_response(q,response,std::strlen(response),*r)==RoutingStatus::Invalid&&!r->count);
    const char* missing=R"({"version":1,"request_id":18,"status":"no_route"})";CHECK(decode_routing_response(q,missing,std::strlen(missing),*r)==RoutingStatus::NoRoute);
    q.via_count=9;CHECK(!valid_routing_request(q));
    DelegatedRouteConfig c;c.enabled=1;std::strcpy(c.url,"https://route.example.net/api/v1/route");CHECK(valid_delegated_route_config(c)&&save_delegated_route_config(c));DelegatedRouteConfig d;CHECK(load_delegated_route_config(d)&&!std::strcmp(c.url,d.url));
    std::strcpy(c.url,"http://192.168.4.10:8080/api/v1/route");CHECK(!valid_delegated_route_config(c));c.allow_http=1;CHECK(valid_delegated_route_config(c));std::strcpy(c.auth.reference,"maps-routing");CHECK(!valid_delegated_route_config(c));c.auth.reference[0]=0;std::strcpy(c.url,"http://8.8.8.8/route");CHECK(!valid_delegated_route_config(c));std::free(r);return 0;
}
