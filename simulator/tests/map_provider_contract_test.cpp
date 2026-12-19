#include "../../src/map_profile_config.h"
#include "../../src/map_remote_search.h"
#include "../../src/map_routing.h"
#include "../../src/radio_manager.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include "Preferences.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <cstddef>
#include <new>
#include <utility>
#include <initializer_list>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
namespace {
std::string shape(std::initializer_list<std::pair<int,int>> points){
    std::string s;int64_t lat=0,lon=0;
    auto add=[&](int64_t d){uint64_t n=d<0?uint64_t(-d*2-1):uint64_t(d*2);while(n>=32){s+=char((n&31)+95);n>>=5;}s+=char(n+63);};
    for(auto p:points){add(p.first-lat);add(p.second-lon);lat=p.first;lon=p.second;}
    std::string escaped;for(char c:s){if(c=='\\'||c=='"')escaped+='\\';escaped+=c;}return escaped;
}
struct LegacyProfile {uint32_t version=1;OnlineConfig online{};DelegatedRouteConfig routing{};DownloadRequest download{};
    uint8_t engine=0,travel=0,avoid=0,trails=1,fallback=0,auto_recalc=0;
    uint8_t zoom=0,coords=0,level=0,search=1,dest=1,recenter=1,doubletap=1,follow=1;
    char graph[scope_path_capacity]="/maps/index/routing/region.rg2";};
struct Header {uint32_t magic=0x4d415032,size=0,checksum=0;Scope scope;char name[profile_name_capacity]{};};
bool save_legacy(){
    LegacyProfile c;c.routing.version=1;c.routing.protocol=RouteProtocol(255);c.routing.enabled=1;std::strcpy(c.routing.url,"https://old.example/route");
    Header h;h.size=sizeof(h)+2+sizeof(c);std::strcpy(h.name,"Old profile");
    std::vector<uint8_t> raw(h.size);std::memcpy(raw.data(),&h,sizeof(h));raw[sizeof(h)]=2;std::memcpy(raw.data()+sizeof(h)+2,&c,sizeof(c));
    uint32_t sum=2166136261u;for(uint8_t b:raw)sum=(sum^b)*16777619u;
    std::memcpy(raw.data()+offsetof(Header,checksum),&sum,4);
    Preferences p;if(!p.begin("map-catalog",false))return false;bool ok=p.putBytes("profile0",raw.data(),raw.size())==raw.size();p.end();return ok;
}
}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    RoutingRequest q;q.id=77;q.via_count=1;q.profile=TravelProfile::Hiking;
    CHECK(route_point(35,-80,q.origin.point)&&route_point(35.01,-80.01,q.via[0].point)&&route_point(35.02,-80.02,q.destination.point));
    std::strcpy(q.origin.name,"Private origin");char body[2048];CHECK(encode_valhalla_request(q,body,sizeof(body))&&std::strstr(body,"\"costing\":\"pedestrian\"")&&std::strstr(body,"use_tracks")&&!std::strstr(body,"Private origin"));
    auto a=shape({{35000000,-80000000},{35005000,-80006000},{35010000,-80010000}}),b=shape({{35010000,-80010000},{35020000,-80020000}});
    std::string response=R"({"trip":{"legs":[{"maneuvers":[{"type":1,"begin_shape_index":0,"end_shape_index":2,"instruction":"Depart"},{"type":4,"begin_shape_index":2,"end_shape_index":2}],"shape":")"+a+R"("},{"shape":")"+b+R"(","maneuvers":[{"type":1,"begin_shape_index":0,"end_shape_index":1},{"type":4,"begin_shape_index":1,"end_shape_index":1,"instruction":"Arrive"}]}],"summary":{"length":3.5,"time":1500.5},"units":"kilometers","status":0}})";
    auto* route=allocate_calculated_route();CHECK(route);
    CHECK(decode_valhalla_response(q,response.data(),response.size(),*route)==RoutingStatus::Ready);
    CHECK(route->count==4&&route->maneuver_count==4&&route->distance_m==3500&&route->duration_s==1501&&route->points[2].lat_e7==350100000);
    CHECK(route->maneuvers[1].type!=ManeuverType::Arrive&&route->maneuvers[2].point_index==2&&route->maneuvers[3].point_index==3&&route->maneuvers[3].type==ManeuverType::Arrive);
    q.max_points=3;CHECK(decode_valhalla_response(q,response.data(),response.size(),*route)==RoutingStatus::Invalid&&!route->count);q.max_points=routing_point_limit;
    CHECK(decode_valhalla_response(q,response.data(),response.size()-1,*route)==RoutingStatus::Invalid&&!route->count);
    auto bad=response;auto pos=bad.find("\"begin_shape_index\":2");CHECK(pos!=std::string::npos);bad[pos+std::strlen("\"begin_shape_index\":")]='9';CHECK(decode_valhalla_response(q,bad.data(),bad.size(),*route)==RoutingStatus::Invalid);
    const char* missing=R"({"error_code":442,"error":"No path"})";CHECK(decode_valhalla_response(q,missing,std::strlen(missing),*route)==RoutingStatus::NoRoute);
    std::free(route);
    RemoteSearchConfig c;CHECK(valid_remote_search_config(c));c.mode=Connectivity::Auto;CHECK(!valid_remote_search_config(c));
    std::strcpy(c.url,"https://search.example/query");CHECK(valid_remote_search_config(c));
    SearchRequest search;std::strcpy(search.query,"Cafe \"quoted\"");search.has_nearby=true;search.nearby=q.origin.point;auto* local_mem=storage_allocate(sizeof(SearchResults));CHECK(local_mem);SearchResults* local=new(local_mem) SearchResults{};
    CHECK(remote_search_wanted(c,search,*local));local->count=1;CHECK(!remote_search_wanted(c,search,*local));local->count=0;local->report.matched=1;CHECK(!remote_search_wanted(c,search,*local));
    search.filter=SearchFilter::Online;CHECK(remote_search_wanted(c,search,*local));search.filter=SearchFilter::Personal;CHECK(!remote_search_wanted(c,search,*local));search.filter=SearchFilter::All;
    CHECK(encode_remote_search_request(search,body,sizeof(body))&&std::strstr(body,"\\\"quoted\\\"")&&!std::strstr(body,"lat")&&!std::strstr(body,"lon"));std::free(local);
    SearchRequest unicode;std::strcpy(unicode.query,"Caf\xc3\xa9");CHECK(encode_remote_search_request(unicode,body,sizeof(body)));
    std::strcpy(unicode.query,"Caf\xc3");CHECK(!encode_remote_search_request(unicode,body,sizeof(body)));
    auto* result_mem=storage_allocate(sizeof(RemoteSearchResult));CHECK(result_mem);auto* results=new(result_mem) RemoteSearchResult{};
    const char* json=R"({"version":1,"results":[{"name":"Caf\u00e9","lat":35,"lon":-80,"category":"coffee","kind":"poi"}]})";
    CHECK(decode_remote_search_response(search,json,std::strlen(json),*results)&&results->count==1&&results->hits[0].kind==SearchKind::Poi&&results->hits[0].location.source==LocationSource::Online&&!std::strcmp(results->hits[0].location.name,"Caf\xc3\xa9"));
    const char* invalid=R"({"version":1,"results":[{"name":"Valid","lat":35,"lon":-80},{"name":"Bad","lat":91,"lon":0}]})";
    CHECK(!decode_remote_search_response(search,invalid,std::strlen(invalid),*results)&&!results->count);std::free(results);
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Off);CHECK(!remote_search_start(c,search));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);CHECK(remote_search_start(c,search));remote_search_cancel();RemoteSearchStatus st;RemoteSearchResult* result=nullptr;CHECK(remote_search_poll(st,result)&&st==RemoteSearchStatus::Cancelled&&!result);
    CHECK(remote_search_start(c,search)&&remote_search_sim_complete(json,std::strlen(json))&&remote_search_poll(st,result)&&st==RemoteSearchStatus::Ready&&result&&result->count==1);std::free(result);
    // The delegated worker uses the same radio admission/revocation policy.
    DelegatedRouteConfig delegate;delegate.enabled=1;std::strcpy(delegate.url,"https://route.example/query");
    q.via_count=0;
    const char* route_response=R"({"version":1,"request_id":77,"status":"ok","distance_m":3000,"duration_s":1500,"geometry":{"type":"LineString","coordinates":[[-80,35],[-80.02,35.02]]}})";
    CHECK(delegated_route_start(delegate,q)&&delegated_route_sim_complete(route_response,std::strlen(route_response)));
    RoutingStatus rs;CalculatedRoute* accepted=nullptr;
    CHECK(delegated_route_poll(rs,accepted)&&rs==RoutingStatus::Ready&&accepted&&accepted->engine==RouteEngine::Delegated);std::free(accepted);
    CHECK(delegated_route_start(delegate,q)&&delegated_route_sim_complete(route_response,std::strlen(route_response)));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Off);
    CHECK(delegated_route_poll(rs,accepted)&&rs==RoutingStatus::Cancelled&&!accepted);
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    std::strcpy(c.url,"http://192.168.1.4:8080/search");CHECK(!valid_remote_search_config(c));c.allow_http=1;CHECK(valid_remote_search_config(c));std::strcpy(c.auth.reference,"maps-search");CHECK(!valid_remote_search_config(c));c.auth.reference[0]=0;
    CHECK(save_legacy());Scope scope;auto* rule_mem=storage_allocate(sizeof(LayerRules));CHECK(rule_mem);auto* rules=new(rule_mem) LayerRules{};MapProfileConfig config;char name[profile_name_capacity];bool legacy=true;
    CHECK(load_full_map_profile(0,name,scope,*rules,config,legacy)&&!legacy&&!std::strcmp(name,"Old profile")&&config.version==2&&config.remote_search.mode==Connectivity::Offline&&delegated_route_protocol(config.routing)==RouteProtocol::Callisto);
    config.routing.protocol=RouteProtocol::Valhalla;config.remote_search=c;CHECK(save_full_map_profile(1,"Remote profile",scope,*rules,config));
    MapProfileConfig loaded;CHECK(load_full_map_profile(1,name,scope,*rules,loaded,legacy)&&!legacy&&loaded.routing.protocol==RouteProtocol::Valhalla&&loaded.remote_search.mode==Connectivity::Auto&&loaded.online.mode==Connectivity::Offline);
    CHECK(apply_full_map_profile(scope,*rules,loaded));RemoteSearchConfig actual;DelegatedRouteConfig routing;
    CHECK(load_remote_search_config(actual)&&!std::strcmp(actual.url,c.url)&&load_delegated_route_config(routing)&&routing.protocol==RouteProtocol::Valhalla);
    actual.mode=Connectivity::Offline;CHECK(save_remote_search_config(actual)&&load_delegated_route_config(routing)&&routing.protocol==RouteProtocol::Valhalla);
    std::free(rules);return 0;
}
