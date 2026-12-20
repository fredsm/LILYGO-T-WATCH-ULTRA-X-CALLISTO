#include "gps_external.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "memory_manager.h"
#include "power_manager.h"
#include "task_policy.h"
#include "tool_policy.h"
#include "vault_manager.h"
#include "storage_manager.h"
#include "fault_recovery.h"
#include <Arduino.h>
#include "flash_preferences.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include "tls_policy.h"
#endif
namespace gps_external {
namespace {
constexpr unsigned stack_size=8192;
Config cfg;
bool loaded=false,pending=false,testing=false,attempted=false,demand_before=false,editing=false;
bool load_attempted=false;uint32_t load_at=0;
uint32_t epoch=0,latest_epoch=0,attempt_at=0,delay_ms=0,failures=0;
Stats info;
Reading result;
std::atomic<Mode> active_mode{Mode::Internal};
std::atomic<bool> active_assist{false},done{false},cancelled{false},ok{false};
const char* worker_status="Provider unavailable";
#ifdef TWATCH_SIMULATOR
std::mutex mutex;
struct Guard{std::lock_guard<std::mutex> lock{mutex};};
#else
portMUX_TYPE mutex=portMUX_INITIALIZER_UNLOCKED;
struct Guard{Guard(){portENTER_CRITICAL(&mutex);}~Guard(){portEXIT_CRITICAL(&mutex);}};
#endif
GpsSnapshot latest;
void publish(const GpsSnapshot& f){Guard lock;latest=f;}
bool load(bool explicit_request=false){
    if(loaded)return true;const auto now=millis();if(!explicit_request&&load_attempted&&uint32_t(now-load_at)<5000)return false;
    load_attempted=true;load_at=now;FlashPreferences p;
    if(!p.begin("gps-external",true)){info.status="Internal flash unavailable; retry";return false;}
    if(p.isKey("provider")){Config c;if(p.getBytesLength("provider")!=sizeof(c)||p.getBytes("provider",&c,sizeof(c))!=sizeof(c)||!valid_config(c)){info.status="Provider settings unavailable or invalid";return false;}cfg=c;}
    if(!p.good()){info.status="Internal flash unavailable; retry";return false;}p.end();loaded=true;
    active_mode.store(cfg.mode);active_assist.store(cfg.assist!=0);info.status=cfg.mode==Mode::Internal?"Internal GPS":"Waiting for provider";
    return true;
}
bool decode(const char* data,size_t size,Reading& r){return cfg.format==Format::Json?json(data,size,r):nmea(data,size,r);}
bool allowed(){return tool_policy_enabled("GPS")&&recovery_operation_allowed(RecoveryOperation::GpsExternal)&&radio_mode_allows(RadioKind::Gps)&&radio_mode_allows(RadioKind::Wifi)&&!power_shutting_down()&&!radio_manager_stats().suspended;}
#ifndef TWATCH_SIMULATOR
struct Headers{bool encoded=false;};
esp_err_t header(esp_http_client_event_t* e){
    if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Content-Encoding")&&strcasecmp(e->header_value,"identity"))static_cast<Headers*>(e->user_data)->encoded=true;
    return ESP_OK;
}
void worker(void*){
    tw_memory::stack_enter(MemoryOwner::GpsExternal,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;char* body=nullptr;Headers headers;bool accepted=false;
    uint32_t start=millis();const bool secure=!strncmp(cfg.url,"https://",8);
    bool internet=network_access_enabled();
    auto live=[&](){return !cancelled.load()&&radio_mode_allows(RadioKind::Gps)&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended&&!power_shutting_down()&&maps::map_auth_current(cfg.auth,epoch)&&(!internet||network_access_enabled())&&uint32_t(millis()-start)<uint32_t(cfg.timeout_s+8)*1000;};
    do{
        if(!live()||wifi_manager_open_temporary(RadioJob::GpsExternal,wifi,!testing)!=WifiTemporaryResult::Connected){worker_status="Wi-Fi unavailable";break;}
        if(!live()||!network_access_url("External GPS",cfg.url)){worker_status="Network denied";break;}
        if(secure&&(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)){worker_status="TLS memory unavailable";break;}
        esp_http_client_config_t http{};http.url=cfg.url;http.timeout_ms=cfg.timeout_s*1000;http.buffer_size=1024;http.disable_auto_redirect=true;http.event_handler=header;http.user_data=&headers;
        if(secure&&!tls_configure_verified(http)){worker_status="TLS unavailable";break;}
        client=esp_http_client_init(&http);if(!client)break;
        uint32_t e=0;if(!maps::map_auth_apply_for(client,cfg.auth,cfg.url,e,ToolId::Gps,"gps-external")||(maps::map_auth_active(cfg.auth)&&e!=epoch)||!live()){worker_status="Vault denied";break;}
        if(esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK||esp_http_client_set_header(client,"Accept",cfg.format==Format::Json?"application/json":"text/plain")!=ESP_OK||
           esp_http_client_set_header(client,"Cache-Control","no-cache")!=ESP_OK||esp_http_client_open(client,0)!=ESP_OK)break;
        int64_t len=esp_http_client_fetch_headers(client);bool chunked=esp_http_client_is_chunked_response(client);
        if(esp_http_client_get_status_code(client)!=200||headers.encoded||(!chunked&&(len<=0||len>response_limit))){worker_status="Response rejected";break;}
        body=static_cast<char*>(storage_allocate(response_limit));if(!body){worker_status="Memory unavailable";break;}
        size_t used=0,cap=chunked?response_limit:size_t(len);
        while(used<cap&&live()){
            int n=esp_http_client_read(client,body+used,int(cap-used));if(n<=0||size_t(n)>cap-used)break;used+=n;if(esp_http_client_is_complete_data_received(client))break;
        }
        if(!live()||!esp_http_client_is_complete_data_received(client)||(!chunked&&used!=cap)||!decode(body,used,result)){worker_status="Invalid or incomplete response";break;}
        accepted=true;worker_status="Provider responded";
    }while(false);
    if(client)esp_http_client_cleanup(client);
    if(body){encryption::clear(body,response_limit);std::free(body);}
    if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
    if(!live())accepted=false;
    tw_memory::stack_leave(MemoryOwner::GpsExternal,stack_size);ok.store(accepted);done.store(true,std::memory_order_release);vTaskDelete(nullptr);
}
#endif
bool start(bool test_request){
    if(pending||!cfg.url[0]||!allowed()||radio_job_busy()||radio_session_active()!=RadioSession::None)return false;
    if(!test_request&&!wifi_manager_connected()){info.status="Connect Wi-Fi to provider";return false;}
    if(!maps::map_auth_current(cfg.auth,vault::session_epoch())){info.status="Unlock Vault";return false;}
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered())){info.status="Task memory unavailable";return false;}
#ifdef TWATCH_SIMULATOR
    (void)test_request;info.status="Simulator: use test fixture";return false;
#else
    epoch=vault::session_epoch();testing=test_request;pending=true;cancelled.store(false);done.store(false);worker_status="Provider unavailable";result={};
    if(watch_tasks::start_background(worker,"gps_external",stack_size,nullptr)!=pdPASS){pending=false;return false;}
    ++info.polls;info.status=testing?"Testing provider":"Polling provider";return true;
#endif
}
void collect(uint32_t now,bool demand){
    if(!pending||!done.load(std::memory_order_acquire))return;
    done.store(false);pending=false;
    bool accepted=ok.load()&&!cancelled.load()&&allowed()&&maps::map_auth_current(cfg.auth,epoch)&&stamp(result,time(nullptr),now,uint32_t(cfg.max_age_s)*1000);
    if(accepted){
        ++info.accepted;failures=0;info.status=testing?"Provider test passed":"External location received";
        if(!testing&&demand){
            auto previous=snapshot();
            if(previous.valid&&result.utc<=previous.utc){
                if(result.utc==previous.utc){info.status="Duplicate timestamp";}else info.status="Older sample rejected";
            }else {latest_epoch=epoch;publish(result.fix);}
        }
    }else{
        ++info.failures;if(failures<6)++failures;info.status=cancelled.load()?"Poll cancelled":ok.load()?"Stale or invalid provider time":worker_status;
    }
    result={};testing=false;attempt_at=now;
    const uint32_t interval=uint32_t(cfg.interval_s)*1000;
    const uint32_t backoff=1000u<<failures;delay_ms=accepted?interval:(interval>backoff?interval:backoff);
}
}
bool valid_config(const Config& c){
    if(c.version!=1||unsigned(c.mode)>2||unsigned(c.format)>1||c.assist>1||!c.interval_s||c.interval_s>60||!c.timeout_s||c.timeout_s>15||!c.max_age_s||c.max_age_s>120||!memchr(c.url,0,sizeof(c.url))||!maps::valid_map_auth(c.auth))return false;
    if(!c.url[0])return c.mode==Mode::Internal&&!maps::map_auth_active(c.auth);
    bool secure=!strncmp(c.url,"https://",8);const char* host=secure?c.url+8:!strncmp(c.url,"http://",7)?c.url+7:nullptr;
    if(!host||!*host||*host=='/'||!strchr(host,'/'))return false;
    for(auto p=c.url;*p;++p)if(static_cast<unsigned char>(*p)<=32||static_cast<unsigned char>(*p)>=127||*p=='?'||*p=='#'||*p=='@'||*p=='\\')return false;
    if(maps::map_auth_active(c.auth)){char origin[129];if(!secure||!maps::map_auth_origin(c.url,origin,sizeof(origin)))return false;}
    return true;
}
Config config(){load(true);return cfg;}
bool settings_ready(){return loaded;}
bool save(const Config& c){
    if(!load(true)||pending||!valid_config(c))return false;FlashPreferences p;if(!p.begin("gps-external",false))return false;
    bool saved=p.putBytes("provider",&c,sizeof(c))==sizeof(c);p.end();if(!saved){
        // Publication may have left a recoverable successor. Reload before
        // polling so a stale cached endpoint cannot outlive that resolution.
        loaded=false;active_mode.store(Mode::Internal);active_assist.store(false);publish({});info.status="Internal flash settings save failed";return false;
    }
    publish({});cfg=c;active_mode.store(cfg.mode);active_assist.store(cfg.assist!=0);attempted=false;failures=0;info.status="Configuration saved";return true;
}
Mode mode(){return active_mode.load();}
bool assist_enabled(){return active_assist.load();}
GpsSnapshot snapshot(){Guard lock;return latest;}
bool test(){return load(true)&&start(true);}
void cancel(){cancelled.store(true);publish({});demand_before=false;}
void stop_demand(){if(pending&&!testing)cancelled.store(true);publish({});demand_before=false;}
void set_editing(bool active){
    editing=active;
    if(active&&pending&&!testing)cancelled.store(true);
    if(!active){attempted=false;demand_before=false;}
}
void tick(uint32_t now,bool demand,bool permit,bool saving){
    if(!load())return;
    if(cfg.mode==Mode::Internal&&!pending)return;
    if(!maps::map_auth_current(cfg.auth,latest_epoch)&&snapshot().valid)publish({});
    demand=demand&&cfg.mode!=Mode::Internal&&permit&&allowed()&&!saving;
    if((!demand&&!testing)||!permit||!allowed()||saving){if(pending)cancelled.store(true);publish({});}
    collect(now,demand);
    if(!demand){demand_before=false;return;}
    if(!demand_before){attempted=false;demand_before=true;}
    if(!editing&&!pending&&(!attempted||uint32_t(now-attempt_at)>=delay_ms)){
        attempted=true;attempt_at=now;delay_ms=uint32_t(cfg.interval_s)*1000;
        if(!start(false)&&delay_ms<5000)delay_ms=5000;
    }
}
Stats stats(){load();auto s=info;s.busy=pending;auto f=snapshot();s.age_ms=f.valid?uint32_t(millis()-f.fix_ms):UINT32_MAX;return s;}
#ifdef TWATCH_SIMULATOR
bool sim_publish(const char* data,size_t size,int64_t utc,uint32_t now){load();Reading r;if(!decode(data,size,r)||!stamp(r,utc,now,uint32_t(cfg.max_age_s)*1000))return false;publish(r.fix);return true;}
#endif
}
