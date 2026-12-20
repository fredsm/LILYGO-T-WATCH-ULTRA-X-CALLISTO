#include "map_remote_search.h"
#include "map_profile_config.h"
#include "map_delegated_route.h"
#include "map_json.h"
#include "storage_manager.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "memory_manager.h"
#include "power_manager.h"
#include "task_policy.h"
#include "vault_manager.h"
#include "flash_preferences.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <strings.h>
#include <new>
#ifndef TWATCH_SIMULATOR
#include "tls_policy.h"
#endif
namespace maps {
namespace {
using Status=RemoteSearchStatus;
struct Job{RemoteSearchConfig config;SearchRequest request;uint32_t epoch;};
std::atomic<bool> pending{false},done{false},cancelled{false};
RemoteSearchResult* result=nullptr;
Status status=Status::Idle;
uint32_t epoch=0;bool auth=false;
constexpr unsigned stack_size=8192;
bool current(){return !cancelled.load()&&radio_mode_allows(RadioKind::Wifi)&&!power_shutting_down()&&(!auth||(vault::state()!=vault::State::Locked&&vault::session_epoch()==epoch));}
void release_result(){if(result){encryption::clear(result,sizeof(*result));std::free(result);result=nullptr;}}
void publish(Status s){if(!current())s=Status::Cancelled;if(s!=Status::Ready)release_result();status=s;done.store(true,std::memory_order_release);}
RemoteSearchResult* allocate_result(){auto* p=storage_allocate(sizeof(RemoteSearchResult));return p?new(p) RemoteSearchResult{}:nullptr;}
bool hit(Json& j,const SearchRequest& q,RemoteSearchResult& out){
    if(!j.take('{')||out.count>=search_result_limit)return false;
    SearchHit h;h.location.source=LocationSource::Online;double lat=0,lon=0;unsigned seen=0;
    do{char key[48];if(!j.str(key,sizeof(key))||!j.take(':'))return false;unsigned bit=0;bool ok=false;
        if(!std::strcmp(key,"name")){bit=1;ok=j.str(h.location.name,sizeof(h.location.name),true)&&h.location.name[0];}
        else if(!std::strcmp(key,"lat")){bit=2;ok=j.num(lat);}
        else if(!std::strcmp(key,"lon")){bit=4;ok=j.num(lon);}
        else if(!std::strcmp(key,"address")){bit=8;ok=j.str(h.address,sizeof(h.address),true);}
        else if(!std::strcmp(key,"category")){bit=16;ok=j.str(h.category,sizeof(h.category),true);}
        else if(!std::strcmp(key,"kind")){bit=32;char kind[16];ok=j.str(kind,sizeof(kind));if(ok){const char* names[]={"place","street","address","poi","trail"};ok=false;for(unsigned i=0;i<5;++i)if(!std::strcmp(kind,names[i])){h.kind=SearchKind(i);ok=true;break;}}}
        else ok=j.skip();if(!ok||(bit&&(seen&bit)))return false;seen|=bit;if(j.take('}'))break;if(!j.take(','))return false;
    }while(true);
    if((seen&7)!=7||!route_point(lat,lon,h.location.point))return false;
    // Remote provider ranking is trusted for relevance, but never displaces
    // high-ranked personal matches. No provider-supplied score is accepted.
    h.score=uint16_t(90-out.count);
    if(q.has_nearby){double d=route_distance(route_coordinate(q.nearby),route_coordinate(h.location.point));if(std::isfinite(d)&&d>=0&&d<UINT32_MAX)h.distance_m=uint32_t(d);}
    out.hits[out.count++]=h;return true;
}
#ifdef TWATCH_SIMULATOR
Job* sim_job=nullptr;
#else
struct Headers{bool encoded=false;};
esp_err_t header(esp_http_client_event_t* e){if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Content-Encoding")&&strcasecmp(e->header_value,"identity"))static_cast<Headers*>(e->user_data)->encoded=true;return ESP_OK;}
void worker(void* p){
    auto* j=static_cast<Job*>(p);tw_memory::stack_enter(MemoryOwner::Maps,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;char* body=nullptr;char* response=nullptr;size_t response_capacity=0;Status s=Status::Transport;
    const uint32_t start=millis(),deadline=uint32_t(j->config.timeout_s)*1000;const bool https=!std::strncmp(j->config.url,"https://",8);
    auto live=[&](){return current()&&!radio_manager_stats().suspended&&uint32_t(millis()-start)<deadline;};
    do{
        if(!live()){s=Status::Denied;break;}
        if(wifi_manager_open_temporary(RadioJob::Maps,wifi)!=WifiTemporaryResult::Connected){s=Status::Unavailable;break;}
        if(!live()||!network_access_url("Maps search",j->config.url)){s=Status::Denied;break;}
        if(https&&(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)){s=Status::Limit;break;}
        body=static_cast<char*>(storage_allocate(1024));if(!body||!encode_remote_search_request(j->request,body,1024)){s=Status::Invalid;break;}
        Headers headers;esp_http_client_config_t cfg{};cfg.url=j->config.url;cfg.timeout_ms=3000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;cfg.event_handler=header;cfg.user_data=&headers;
        if(https&&!tls_configure_verified(cfg)){s=Status::Denied;break;}
        client=esp_http_client_init(&cfg);if(!client)break;
        uint32_t e=0;if(!map_auth_apply(client,j->config.auth,j->config.url,e)||!live()||(auth&&e!=j->epoch)){s=Status::Denied;break;}
        if(esp_http_client_set_method(client,HTTP_METHOD_POST)!=ESP_OK||esp_http_client_set_header(client,"Content-Type","application/json")!=ESP_OK||esp_http_client_set_header(client,"Accept","application/json")!=ESP_OK||esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK)break;
        size_t n=std::strlen(body);if(!live()||esp_http_client_open(client,int(n))!=ESP_OK)break;
        size_t sent=0;while(sent<n&&live()){int k=esp_http_client_write(client,body+sent,int(n-sent));if(k<=0||size_t(k)>n-sent)break;sent+=k;}if(sent!=n||!live())break;
        int64_t length=esp_http_client_fetch_headers(client);int code=esp_http_client_get_status_code(client);bool chunked=esp_http_client_is_chunked_response(client);
        if(code==401||code==403){s=Status::Denied;break;}
        if(code!=200||headers.encoded||(!chunked&&length<=0))break;
        if(!chunked&&uint64_t(length)>remote_search_response_limit){s=Status::Limit;break;}
        size_t cap=chunked?remote_search_response_limit:size_t(length);
        response_capacity=cap+1;response=static_cast<char*>(storage_allocate(response_capacity));if(!response){s=Status::Limit;break;}
        size_t used=0;while(used<cap&&live()){size_t want=cap-used;if(want>4096)want=4096;int k=esp_http_client_read(client,response+used,int(want));if(k<=0||size_t(k)>want)break;used+=k;if(esp_http_client_is_complete_data_received(client))break;}
        if(!live()||(!chunked&&used!=cap)||!esp_http_client_is_complete_data_received(client)){if(chunked&&used==cap)s=Status::Limit;break;}
        result=allocate_result();s=!result?Status::Limit:decode_remote_search_response(j->request,response,used,*result)?Status::Ready:Status::Invalid;
    }while(false);
    if(client)esp_http_client_cleanup(client);if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
    if(body){encryption::clear(body,1024);std::free(body);}if(response){encryption::clear(response,response_capacity);std::free(response);}
    if(uint32_t(millis()-start)>=deadline)s=Status::Timeout;else if(!current())s=Status::Cancelled;
    encryption::clear(j,sizeof(*j));std::free(j);tw_memory::stack_leave(MemoryOwner::Maps,stack_size);publish(s);vTaskDelete(nullptr);
}
#endif
}
const char* remote_search_status_name(RemoteSearchStatus s){const char* text[]={"","Online search complete","Invalid search response","Online search unavailable","Online search denied","Online search cancelled","Online search timed out","Online search limit exceeded","Online search transport error"};return unsigned(s)<9?text[unsigned(s)]:"Online search failed";}
bool valid_remote_search_config(const RemoteSearchConfig& c){
    if(c.version!=1||unsigned(c.mode)>2||c.allow_http>1||c.timeout_s<5||c.timeout_s>120||!std::memchr(c.url,0,sizeof(c.url))||!valid_map_auth(c.auth))return false;
    if(!c.url[0])return c.mode==Connectivity::Offline&&!map_auth_active(c.auth);
    return valid_map_service_endpoint(c.url,c.allow_http,c.auth);
}
bool load_remote_search_config(RemoteSearchConfig& c){
    auto profile=map_config_scratch<MapProfileConfig>();if(!profile)return false;if(load_active_profile_config(*profile)){c=profile->remote_search;return true;}
    c=RemoteSearchConfig{};if(!map_active_config_fallback_allowed())return false;FlashPreferences p;if(!p.begin("map-search",true))return false;bool ok=p.getBytesLength("provider")==sizeof(c)&&p.getBytes("provider",&c,sizeof(c))==sizeof(c)&&valid_remote_search_config(c);p.end();if(!ok)c=RemoteSearchConfig{};return ok;
}
bool save_remote_search_config(const RemoteSearchConfig& c){
    if(!valid_remote_search_config(c))return false;auto profile=map_config_scratch<MapProfileConfig>();if(!profile)return false;if(load_active_profile_config(*profile)){profile->remote_search=c;return save_active_profile_config(*profile);}if(!map_active_config_fallback_allowed())return false;
    FlashPreferences p;if(!p.begin("map-search",false))return false;bool ok=p.putBytes("provider",&c,sizeof(c))==sizeof(c);p.end();return ok;
}
bool remote_search_wanted(const RemoteSearchConfig& c,const SearchRequest& q,const SearchResults& r){
    if(!valid_remote_search_config(c)||c.mode==Connectivity::Offline||!q.query[0]||!std::memchr(q.query,0,sizeof(q.query))||unsigned(q.filter)>unsigned(SearchFilter::Online)||q.filter==SearchFilter::Personal||q.filter==SearchFilter::Imported)return false;
    GeographicLocation loc;if(search_coordinate(q.query,loc))return false;
    if(q.filter==SearchFilter::Online||c.mode==Connectivity::Online)return true;
    return !r.count&&!r.report.matched; // local personal hits also avoid needless disclosure
}
bool encode_remote_search_request(const SearchRequest& q,char* out,size_t cap){
    if(!out||!cap||!q.query[0]||!std::memchr(q.query,0,sizeof(q.query))||q.filter==SearchFilter::Personal||q.filter==SearchFilter::Imported||unsigned(q.filter)>unsigned(SearchFilter::Online))return false;
    GeographicLocation coordinate;if(search_coordinate(q.query,coordinate))return false;
    size_t used=0;auto add=[&](char c){if(used+1>=cap)return false;out[used++]=c;out[used]=0;return true;};
    auto text=[&](const char* t){while(*t)if(!add(*t++))return false;return true;};
    if(!text("{\"version\":1,\"query\":\""))return false;
    for(auto p=q.query;*p;++p){unsigned char c=*p;if(c<32||c==127)return false;if((c=='"'||c=='\\')&&!add('\\'))return false;if(!add(char(c)))return false;}
    if(!text("\",\"limit\":32}"))return false;
    // A byte-limited query may end in a partial UTF-8 character; never send
    // malformed JSON to the user's endpoint.
    Json json{out,out+used};return json.skip()&&json.p==json.end;
}
bool decode_remote_search_response(const SearchRequest& q,const char* data,size_t size,RemoteSearchResult& out){
    out.count=0;if(!data||!size||size>remote_search_response_limit)return false;Json j{data,data+size};unsigned seen=0;bool ok=j.take('{');
    while(ok){char key[48];if(!j.str(key,sizeof(key))||!j.take(':')){ok=false;break;}unsigned bit=0;bool good=false;
        if(!std::strcmp(key,"version")){uint32_t v;bit=1;good=j.uint(v)&&v==1;}
        else if(!std::strcmp(key,"results")){bit=2;if(seen&bit||!j.take('[')){ok=false;break;}if(j.take(']'))good=true;else do{if(!hit(j,q,out))break;if(j.take(']')){good=true;break;}}while(j.take(','));}
        else good=j.skip();if(!good||(bit&&(seen&bit))){ok=false;break;}seen|=bit;if(j.take('}'))break;if(!j.take(',')){ok=false;break;}
    }
    j.ws();if(!ok||j.p!=j.end||seen!=3){out.count=0;return false;}return true;
}
bool remote_search_start(const RemoteSearchConfig& c,const SearchRequest& q){
    if(pending.load()||!valid_remote_search_config(c)||c.mode==Connectivity::Offline||!q.query[0]||!std::memchr(q.query,0,sizeof(q.query))||unsigned(q.filter)>unsigned(SearchFilter::Online)||q.filter==SearchFilter::Personal||q.filter==SearchFilter::Imported||!radio_mode_allows(RadioKind::Wifi)||radio_job_busy()||power_shutting_down())return false;
    GeographicLocation coordinate;if(search_coordinate(q.query,coordinate))return false;
    if(map_auth_active(c.auth)&&vault::state()==vault::State::Locked)return false;
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered()))return false;
    auto* p=storage_allocate(sizeof(Job));if(!p)return false;auto* j=new(p) Job{c,q,vault::session_epoch()};
    auth=map_auth_active(c.auth);epoch=j->epoch;result=nullptr;cancelled.store(false);done.store(false);pending.store(true);
#ifdef TWATCH_SIMULATOR
    sim_job=j;return true;
#else
    if(watch_tasks::start_background(worker,"map_search",stack_size,j)!=pdPASS){encryption::clear(j,sizeof(*j));std::free(j);pending.store(false);return false;}return true;
#endif
}
bool remote_search_pending(){return pending.load();}
void remote_search_cancel(){cancelled.store(true);
#ifdef TWATCH_SIMULATOR
    if(sim_job){encryption::clear(sim_job,sizeof(*sim_job));std::free(sim_job);sim_job=nullptr;publish(Status::Cancelled);}
#endif
}
bool remote_search_poll(RemoteSearchStatus& s,RemoteSearchResult*& out){out=nullptr;if(!pending.load()||!done.load(std::memory_order_acquire))return false;s=current()?status:Status::Cancelled;if(s==Status::Ready)out=result;else release_result();result=nullptr;done.store(false);pending.store(false);return true;}
#ifdef TWATCH_SIMULATOR
bool remote_search_sim_complete(const char* data,size_t size){if(!sim_job)return false;result=allocate_result();auto s=!result?Status::Limit:decode_remote_search_response(sim_job->request,data,size,*result)?Status::Ready:Status::Invalid;encryption::clear(sim_job,sizeof(*sim_job));std::free(sim_job);sim_job=nullptr;publish(s);return true;}
#endif
}
