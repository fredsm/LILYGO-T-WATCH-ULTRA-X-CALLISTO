#include "map_delegated_route.h"
#include "map_profile_config.h"
#include "map_online_config.h"
#include "storage_manager.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "power_manager.h"
#include "memory_manager.h"
#include "task_policy.h"
#include "vault_manager.h"
#include "flash_preferences.h"
#include <atomic>
#include <cstring>
#include <strings.h>
#include <cstdlib>
#include <new>
#include <cstdio>
#ifndef TWATCH_SIMULATOR
#include <Arduino.h>
#include "tls_policy.h"
#endif
namespace maps {
namespace {
struct Job{DelegatedRouteConfig config;RoutingRequest request;uint32_t epoch;};
std::atomic<bool> pending{false},done{false},cancelled{false};
CalculatedRoute* result=nullptr;
RoutingStatus status=RoutingStatus::Idle;
uint32_t result_epoch=0;bool authenticated=false;
constexpr unsigned stack_size=8192;
bool local_http(const char* url){
    if(std::strncmp(url,"http://",7))return false;
    const char* p=url+7;unsigned octets[4]{};
    for(unsigned i=0;i<4;++i){unsigned n=0;while(*p>='0'&&*p<='9'){if(++n>3)return false;octets[i]=octets[i]*10+unsigned(*p++-'0');if(octets[i]>255)return false;}if(!n)return false;if(i<3&&*p++!='.')return false;}
    // Explicit opt-in only for private RFC1918 numeric addresses.
    if(!(octets[0]==10||(octets[0]==172&&octets[1]>=16&&octets[1]<=31)||(octets[0]==192&&octets[1]==168)))return false;
    if(*p==':'){++p;unsigned n=0,port=0;while(*p>='0'&&*p<='9'){if(++n>5)return false;port=port*10+unsigned(*p++-'0');}if(!n||!port||port>65535)return false;}
    if(*p!='/')return false;
    for(;*p;++p){unsigned char c=*p;if(c<=32||c>=127||c=='#'||c=='?'||c=='@'||c=='\\'||c=='%'||c=='{'||c=='}')return false;}return true;
}
bool current(){return !cancelled.load()&&radio_mode_allows(RadioKind::Wifi)&&!power_shutting_down()&&(!authenticated||(vault::state()!=vault::State::Locked&&vault::session_epoch()==result_epoch));}
void publish(RoutingStatus s){if(!current())s=RoutingStatus::Cancelled;if(s!=RoutingStatus::Ready){std::free(result);result=nullptr;}status=s;done.store(true,std::memory_order_release);}
#ifdef TWATCH_SIMULATOR
Job* sim_job=nullptr;
#else
struct Headers{bool encoded=false;};
esp_err_t header(esp_http_client_event_t* e){if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Content-Encoding")&&strcasecmp(e->header_value,"identity"))static_cast<Headers*>(e->user_data)->encoded=true;return ESP_OK;}
void worker(void* p){
    auto* j=static_cast<Job*>(p);tw_memory::stack_enter(MemoryOwner::Maps,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;char* body=nullptr;char* response=nullptr;size_t response_capacity=0;RoutingStatus s=RoutingStatus::Transport;
    const uint32_t start=millis(),deadline=uint32_t(j->config.timeout_s)*1000;const bool https=!std::strncmp(j->config.url,"https://",8);
    auto live=[&](){return current()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended&&!power_shutting_down()&&uint32_t(millis()-start)<deadline;};
    do{
        if(!live()){s=RoutingStatus::Denied;break;}
        if(wifi_manager_open_temporary(RadioJob::Maps,wifi)!=WifiTemporaryResult::Connected){s=RoutingStatus::Unavailable;break;}
        if(!live()||!network_access_url("Maps routing",j->config.url)){s=RoutingStatus::Denied;break;}
        if(https&&(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)){s=RoutingStatus::Limit;break;}
        body=static_cast<char*>(storage_allocate(2048));if(!body||!(delegated_route_protocol(j->config)==RouteProtocol::Valhalla?encode_valhalla_request(j->request,body,2048):encode_routing_request(j->request,body,2048))){s=RoutingStatus::Limit;break;}
        Headers headers;esp_http_client_config_t cfg{};cfg.url=j->config.url;cfg.timeout_ms=3000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;cfg.event_handler=header;cfg.user_data=&headers;
        if(https&&!tls_configure_verified(cfg)){s=RoutingStatus::Denied;break;}
        client=esp_http_client_init(&cfg);if(!client)break;
        uint32_t epoch=0;if(!map_auth_apply(client,j->config.auth,j->config.url,epoch)||!live()||(authenticated&&epoch!=j->epoch)){s=RoutingStatus::Denied;break;}
        if(esp_http_client_set_method(client,HTTP_METHOD_POST)!=ESP_OK||esp_http_client_set_header(client,"Content-Type","application/json")!=ESP_OK||esp_http_client_set_header(client,"Accept","application/json")!=ESP_OK||esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK)break;
        size_t n=std::strlen(body);if(!live()||esp_http_client_open(client,int(n))!=ESP_OK)break;
        size_t sent=0;while(sent<n&&live()){int k=esp_http_client_write(client,body+sent,int(n-sent));if(k<=0||size_t(k)>n-sent)break;sent+=k;}if(sent!=n||!live())break;
        int64_t length=esp_http_client_fetch_headers(client);int code=esp_http_client_get_status_code(client);
        if(code==401||code==403){s=RoutingStatus::Denied;break;}const bool valhalla=delegated_route_protocol(j->config)==RouteProtocol::Valhalla;
        const bool chunked=esp_http_client_is_chunked_response(client);
        if((code!=200&&!(valhalla&&code==400))||headers.encoded||(!chunked&&length<=0))break;
        if(!chunked&&uint64_t(length)>routing_response_limit){s=RoutingStatus::Limit;break;}
        size_t cap=chunked?routing_response_limit:size_t(length);
        response_capacity=cap+1;response=static_cast<char*>(storage_allocate(response_capacity));if(!response){s=RoutingStatus::Limit;break;}
        size_t used=0;while(used<cap&&live()){size_t want=cap-used;if(want>4096)want=4096;int k=esp_http_client_read(client,response+used,int(want));if(k<=0||size_t(k)>want)break;used+=k;if(esp_http_client_is_complete_data_received(client))break;}
        if(!live()||(!chunked&&used!=cap)||!esp_http_client_is_complete_data_received(client)){if(used==cap&&chunked)s=RoutingStatus::Limit;break;}
        result=allocate_calculated_route();if(!result){s=RoutingStatus::Limit;break;}
        s=valhalla?decode_valhalla_response(j->request,response,used,*result):decode_routing_response(j->request,response,used,*result);
        if(code!=200&&s==RoutingStatus::Ready)s=RoutingStatus::Invalid;
    }while(false);
    if(client)esp_http_client_cleanup(client);if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
    if(body){encryption::clear(body,2048);std::free(body);}if(response){encryption::clear(response,response_capacity);std::free(response);}
    if(uint32_t(millis()-start)>=deadline)s=RoutingStatus::Timeout;else if(!current())s=RoutingStatus::Cancelled;
    encryption::clear(j,sizeof(*j));std::free(j);tw_memory::stack_leave(MemoryOwner::Maps,stack_size);publish(s);vTaskDelete(nullptr);
}
#endif
}
RouteProtocol delegated_route_protocol(const DelegatedRouteConfig& c){return c.version==1?RouteProtocol::Callisto:c.protocol;}
const char* route_protocol_name(RouteProtocol p){return p==RouteProtocol::Valhalla?"Valhalla":"CALLISTO JSON";}
bool valid_map_service_endpoint(const char* url,bool allow_http,const MapAuth& auth){
    if(!url||!valid_map_auth(auth))return false;
    return valid_https_map_url(url)||(allow_http&&!map_auth_active(auth)&&local_http(url));
}
bool valid_delegated_route_config(const DelegatedRouteConfig& c){
    if((c.version!=1&&c.version!=2)||unsigned(delegated_route_protocol(c))>1||c.enabled>1||c.allow_http>1||c.timeout_s<5||c.timeout_s>120||!std::memchr(c.url,0,sizeof(c.url))||!valid_map_auth(c.auth))return false;
    if(!c.url[0])return !c.enabled&&!map_auth_active(c.auth);
    return valid_map_service_endpoint(c.url,c.allow_http,c.auth);
}
bool load_delegated_route_config(DelegatedRouteConfig& c){auto profile=map_config_scratch<MapProfileConfig>();if(!profile)return false;if(load_active_profile_config(*profile)){c=profile->routing;return true;}c=DelegatedRouteConfig{};if(!map_active_config_fallback_allowed())return false;FlashPreferences p;if(!p.begin("map-routing",true))return false;bool ok=p.getBytesLength("delegate")==sizeof(c)&&p.getBytes("delegate",&c,sizeof(c))==sizeof(c)&&valid_delegated_route_config(c);p.end();if(!ok)c=DelegatedRouteConfig{};else if(c.version==1){c.version=2;c.protocol=RouteProtocol::Callisto;}return ok;}
bool save_delegated_route_config(const DelegatedRouteConfig& c){if(!valid_delegated_route_config(c))return false;auto profile=map_config_scratch<MapProfileConfig>();if(!profile)return false;if(load_active_profile_config(*profile)){profile->routing=c;return save_active_profile_config(*profile);}if(!map_active_config_fallback_allowed())return false;FlashPreferences p;if(!p.begin("map-routing",false))return false;bool ok=p.putBytes("delegate",&c,sizeof(c))==sizeof(c);p.end();return ok;}
bool delegated_route_start(const DelegatedRouteConfig& c,const RoutingRequest& r){
    if(pending.load()||!c.enabled||!valid_delegated_route_config(c)||!valid_routing_request(r)||!radio_mode_allows(RadioKind::Wifi)||radio_job_busy()||power_shutting_down())return false;
    if(map_auth_active(c.auth)&&vault::state()==vault::State::Locked)return false;
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered()))return false;
    auto* m=storage_allocate(sizeof(Job)<1024?1024:sizeof(Job));if(!m)return false;auto* j=new(m) Job{c,r,vault::session_epoch()};
    authenticated=map_auth_active(c.auth);result_epoch=j->epoch;result=nullptr;cancelled.store(false);done.store(false);pending.store(true);status=RoutingStatus::Working;
#ifdef TWATCH_SIMULATOR
    sim_job=j;return true;
#else
    if(watch_tasks::start_background(worker,"map_route",stack_size,j)!=pdPASS){std::free(j);pending.store(false);return false;}return true;
#endif
}
bool delegated_route_pending(){return pending.load();}
void delegated_route_cancel(){cancelled.store(true);
#ifdef TWATCH_SIMULATOR
    if(sim_job){std::free(sim_job);sim_job=nullptr;publish(RoutingStatus::Cancelled);}
#endif
}
bool delegated_route_poll(RoutingStatus& s,CalculatedRoute*& out){out=nullptr;if(!pending.load()||!done.load(std::memory_order_acquire))return false;s=current()?status:RoutingStatus::Cancelled;if(s==RoutingStatus::Ready)out=result;else std::free(result);result=nullptr;pending.store(false);done.store(false);return true;}
#ifdef TWATCH_SIMULATOR
bool delegated_route_sim_complete(const char* json,size_t size){if(!sim_job)return false;result=allocate_calculated_route();auto s=result?(delegated_route_protocol(sim_job->config)==RouteProtocol::Valhalla?decode_valhalla_response(sim_job->request,json,size,*result):decode_routing_response(sim_job->request,json,size,*result)):RoutingStatus::Limit;std::free(sim_job);sim_job=nullptr;publish(s);return true;}
#endif
}
