#include "api_client.h"
#include "radio_manager.h"
#include "wifi_manager.h"
#include "vault_manager.h"
#include "tool_policy.h"
#include "network_access.h"
#include "memory_manager.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "task_policy.h"
// Arduino/IPAddress must be declared before ESP-IDF HTTP/lwIP headers.
#include <Arduino.h>
#include "tls_policy.h"
#include <FFat.h>
#include "internal_flash_gate.h"
#include <atomic>
#include <cstring>
#include <strings.h>
#include <initializer_list>
#include <cstdio>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_timer.h>
#endif
namespace {
constexpr auto owner=MemoryOwner::ApiClient;
enum class Run:uint8_t { Idle,Working,Ok,Failed,Denied,Cancelled,Simulated };
std::atomic<Run> state{Run::Idle};std::atomic<bool> cancel{false};
std::atomic<int> last_slot{-1},last_http{0};std::atomic<uint32_t> last_bytes{0};
bool flexible[API_PROFILE_COUNT]{};
uint32_t due[API_PROFILE_COUNT]{},interval[API_PROFILE_COUNT]{};
constexpr unsigned history_capacity=8;
ApiClientHistory history[history_capacity];unsigned history_head=0,history_used=0;
bool history_pending=false;uint32_t run_started=0;
void record_finished(){
    if(!history_pending||state.load(std::memory_order_acquire)==Run::Working)return;
    auto status=api_client_status();auto& h=history[history_head];h.slot=status.slot;h.http=status.http;h.bytes=status.bytes;h.text=status.text;h.finished_ms=millis();h.duration_ms=h.finished_ms-run_started;
    history_head=(history_head+1)%history_capacity;if(history_used<history_capacity)++history_used;history_pending=false;
}
bool initialized=false;
ApiProfile* alloc(){auto* p=tw_memory::allocate(owner,sizeof(ApiProfile));return p?new(p)ApiProfile:nullptr;}
void release(ApiProfile* p){if(p){encryption::clear(p,sizeof(*p));tw_memory::release(owner,p,sizeof(*p));}}
void key(unsigned i,char (&out)[32],const char* suffix=""){snprintf(out,sizeof(out),"/Settings/api-%u.bin%s",i,suffix);}
bool mount(){return FFat.begin(false,"/fs");}
bool remove_path(const char* path){return !FFat.exists(path)||FFat.remove(path);}

template<size_t N>bool terminated(const char (&s)[N]){return memchr(s,0,N)!=nullptr;}
bool token(const char* name){
    if(!*name)return false;
    for(auto* p=name;*p;++p)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='-'||*p=='_'))return false;
    for(auto blocked:{"Host","Content-Length","Transfer-Encoding","Connection","Content-Type","Accept-Encoding","Upgrade","Proxy-Authorization","Cookie","Set-Cookie"})if(!strcasecmp(name,blocked))return false;
    return true;
}
bool origin(const char* url,char (&out)[257]){
    bool secure=!strncmp(url,"https://",8);const char* p=secure?url+8:!strncmp(url,"http://",7)?url+7:nullptr;
    if(!p||!*p)return false;for(auto* c=url;*c;++c)if(static_cast<unsigned char>(*c)<=32||static_cast<unsigned char>(*c)>=127||*c=='#'||*c=='\\')return false;
    size_t n=strcspn(p,"/?");if(!n||memchr(p,'@',n)||memchr(p,'%',n))return false;
    size_t len=size_t(p-url)+n;if(len>=sizeof(out))return false;memcpy(out,url,len);out[len]=0;return true;
}
bool valid(const ApiProfile& p){
    if(p.version!=1||p.method>4||(p.interval_minutes&&(p.interval_minutes<5||p.interval_minutes>1440))||!terminated(p.name)||!p.name[0]||!terminated(p.url)||!terminated(p.body)||((p.method==0||p.method==4)&&p.body[0]))return false;
    char base[257];if(!origin(p.url,base))return false;
    for(auto& h:p.headers){if(!terminated(h.name)||!terminated(h.reference)||bool(h.name[0])!=bool(h.reference[0]))return false;if(h.name[0]&&(!token(h.name)||strncmp(p.url,"https://",8)))return false;}
    return !p.headers[0].name[0]||!p.headers[1].name[0]||strcasecmp(p.headers[0].name,p.headers[1].name);
}
bool allowed(){return !cancel.load()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;}
#ifndef TWATCH_SIMULATOR
Run transact(const ApiProfile& p){
    if(!allowed())return Run::Cancelled;
    WifiTemporaryLease lease;if(wifi_manager_open_temporary(RadioJob::ApiClient,lease)!=WifiTemporaryResult::Connected)return Run::Denied;
    struct CloseWifi{WifiTemporaryLease& l;~CloseWifi(){wifi_manager_close_temporary(l);}} close{lease};
    if(!allowed()||!network_access_url("API Tools",p.url))return Run::Denied;
    esp_http_client_config_t cfg{};cfg.url=p.url;cfg.timeout_ms=3000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;
    if(!strncmp(p.url,"https://",8)){
        // A second TLS socket beside Panel must not consume the remaining radio SRAM.
        if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024||!tls_configure_verified(cfg))return Run::Denied;
    }
    auto client=esp_http_client_init(&cfg);if(!client)return Run::Failed;
    struct Close{esp_http_client_handle_t h;~Close(){esp_http_client_cleanup(h);}} end{client};
    const esp_http_client_method_t methods[]={HTTP_METHOD_GET,HTTP_METHOD_POST,HTTP_METHOD_PUT,HTTP_METHOD_PATCH,HTTP_METHOD_DELETE};
    if(esp_http_client_set_method(client,methods[p.method])!=ESP_OK||esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK)return Run::Failed;
    size_t bytes=strlen(p.body);
    if(bytes&&esp_http_client_set_header(client,"Content-Type","application/json")!=ESP_OK)return Run::Failed;
    bool uses_secret=false;auto version=vault::session_epoch();char base[257]{};if(!origin(p.url,base))return Run::Denied;
    for(auto& h:p.headers)if(h.name[0]){
        uses_secret=true;
        auto* record=static_cast<vault::Record*>(tw_memory::allocate(owner,sizeof(vault::Record)));if(!record)return Run::Failed;
        new(record)vault::Record;
        auto status=vault::get(ToolId::Api,h.reference,*record);
        bool ok=status==vault::Result::Ok&&record->kind==vault::Kind::Api&&!strcmp(record->detail,base)&&!strcasecmp(record->user,h.name);
        if(ok)for(const char* c=record->secret;*c;++c)if(static_cast<unsigned char>(*c)<32||static_cast<unsigned char>(*c)>=127){ok=false;break;}
        if(ok)ok=esp_http_client_set_header(client,h.name,record->secret)==ESP_OK;
        encryption::clear(record,sizeof(*record));tw_memory::release(owner,record,sizeof(*record));
        if(!ok)return Run::Denied;
    }
    auto gate=[&](){return allowed()&&(!uses_secret||(vault::session_epoch()==version&&vault::state()!=vault::State::Locked));};
    if(!gate())return Run::Cancelled;
    int64_t deadline=esp_timer_get_time()+15000000;
    if(esp_http_client_open(client,bytes)!=ESP_OK)return Run::Failed;
    for(size_t sent=0;sent<bytes;){if(!gate()||esp_timer_get_time()>=deadline)return Run::Cancelled;int n=esp_http_client_write(client,p.body+sent,bytes-sent);if(n<=0)return Run::Failed;sent+=n;}
    int64_t length=esp_http_client_fetch_headers(client);int code=esp_http_client_get_status_code(client);last_http.store(code);
    if(code<100||code>599||(code>=300&&code<400)||length>16384||length<0)return Run::Failed;
    uint8_t buf[512];uint32_t total=0;
    while(!esp_http_client_is_complete_data_received(client)){
        if(!gate()||esp_timer_get_time()>=deadline)return Run::Cancelled;
        int n=esp_http_client_read(client,reinterpret_cast<char*>(buf),sizeof(buf));if(n<0||(!n&&!esp_http_client_is_complete_data_received(client)))return Run::Failed;
        total+=n;if(total>16384)return Run::Failed;
    }
    last_bytes.store(total);return code>=200&&code<300?Run::Ok:Run::Failed;
}
void worker(void* arg){tw_memory::stack_enter(owner,8192);auto* p=static_cast<ApiProfile*>(arg);Run r=transact(*p);release(p);tw_memory::stack_leave(owner,8192);state.store(r,std::memory_order_release);vTaskDelete(nullptr);}
#endif
bool read_locked(unsigned slot,ApiProfile& out){
    char path[32],bak[32];key(slot,path);key(slot,bak,".bak");
    if(FFat.exists(bak))return false; // ambiguous interrupted write: no scheduled action
    auto f=FFat.open(path,FILE_READ);bool ok=f&&f.size()==sizeof(out)&&f.read(reinterpret_cast<uint8_t*>(&out),sizeof(out))==sizeof(out)&&valid(out);f.close();return ok;
}
void init_profiles(){
    if(initialized)return;InternalFlashLease gate;if(!gate||!mount())return;
    auto* p=alloc();if(!p)return;
    for(unsigned i=0;i<API_PROFILE_COUNT;++i)if(read_locked(i,*p)){flexible[i]=p->method==0;interval[i]=p->interval_minutes;due[i]=millis()+interval[i]*60000;}
    release(p);initialized=true;
}
}
bool api_client_inventory(uint8_t& mask){
    mask=0;InternalFlashLease gate;if(!gate||!mount())return false;
    for(unsigned i=0;i<API_PROFILE_COUNT;++i){char p[32],bak[32];key(i,p);key(i,bak,".bak");if(FFat.exists(p)||FFat.exists(bak))mask|=uint8_t(1u<<i);}
    return true;
}
bool api_client_load(unsigned slot,ApiProfile& out){
    if(slot>=API_PROFILE_COUNT)return false;InternalFlashLease gate;return gate&&mount()&&read_locked(slot,out);
}
bool api_client_save(unsigned slot,const ApiProfile& profile){
    if(slot>=API_PROFILE_COUNT||api_client_running()||!valid(profile))return false;
    init_profiles();InternalFlashLease gate;if(!gate||!mount()||(!FFat.exists("/Settings")&&!FFat.mkdir("/Settings")))return false;
    char path[32],tmp[32],bak[32];key(slot,path);key(slot,tmp,".tmp");key(slot,bak,".bak");
    if(!remove_path(tmp))return false;
    auto f=FFat.open(tmp,FILE_WRITE);bool ok=f&&f.write(reinterpret_cast<const uint8_t*>(&profile),sizeof(profile))==sizeof(profile);f.flush();f.close();
    auto* verify=alloc();if(!verify)return false;
    f=FFat.open(tmp,FILE_READ);ok=ok&&f&&f.size()==sizeof(profile)&&f.read(reinterpret_cast<uint8_t*>(verify),sizeof(profile))==sizeof(profile)&&memcmp(verify,&profile,sizeof(profile))==0;f.close();release(verify);
    if(!ok){remove_path(tmp);return false;}
    // Explicit save may replace an interrupted transaction; ambiguous records
    // never run automatically until a successful save.
    bool had=FFat.exists(path);if(!remove_path(bak)||(had&&!FFat.rename(path,bak)))return false;
    if(!FFat.rename(tmp,path)){if(had)FFat.rename(bak,path);return false;}
    if(!remove_path(bak))return false;
    flexible[slot]=profile.method==0;
    interval[slot]=profile.interval_minutes;due[slot]=millis()+interval[slot]*60000;return true;
}
bool api_client_remove(unsigned slot){
    if(slot>=API_PROFILE_COUNT||api_client_running())return false;init_profiles();
    InternalFlashLease gate;if(!gate||!mount())return false;
    char path[32],tmp[32],bak[32];key(slot,path);key(slot,tmp,".tmp");key(slot,bak,".bak");
    if(!remove_path(path)||!remove_path(tmp)||!remove_path(bak))return false;
    interval[slot]=0;return true;
}
bool api_client_running(){return state.load(std::memory_order_acquire)==Run::Working;}
void api_client_stop(){cancel.store(true);}
bool api_client_run(unsigned slot){
    record_finished();
    if(api_client_running()||!tool_policy_enabled("API Tools")||!radio_mode_allows(RadioKind::Wifi)||radio_session_active()!=RadioSession::None||radio_job_busy()||pin_lock_active()||power_shutting_down())return false;
    auto* p=alloc();if(!p)return false;if(!api_client_load(slot,*p)){release(p);return false;}
    cancel.store(false);last_slot.store(slot);last_http.store(0);last_bytes.store(0);run_started=millis();history_pending=true;
#ifdef TWATCH_SIMULATOR
    release(p);state.store(Run::Simulated);return true;
#else
    if(!tw_memory::optional_stack_ready(8192,!wifi_manager_powered())){release(p);state.store(Run::Denied);return false;}
    state.store(Run::Working,std::memory_order_release);
    if(watch_tasks::start_background(worker,"api_client",8192,p)!=pdPASS){release(p);state.store(Run::Failed);return false;}return true;
#endif
}
namespace {
int scheduled_slot(uint32_t now){
    for(unsigned i=0;i<API_PROFILE_COUNT;++i)
        if(interval[i] && int32_t(now-due[i])>=0)return int(i);
    return -1;
}
bool schedule_allowed(){
    return initialized && !api_client_running() && !pin_lock_active() &&
           !power_shutting_down() && tool_policy_enabled("API Tools") && radio_mode_allows(RadioKind::Wifi);
}
}
void api_client_wakes(BackgroundDeadlines& jobs,uint32_t now){
    bool checked=false;
    for(unsigned i=0;i<API_PROFILE_COUNT;++i){
        if(!interval[i])continue;
        if(!checked && !schedule_allowed())return;
        checked=true;
        jobs.add(snooze_remaining(due[i],now),WakeReason::ApiSchedule,flexible[i]?5000u:0u);
    }
}
uint32_t api_client_next_ms(uint32_t now){
    BackgroundDeadlines jobs;
    api_client_wakes(jobs,now);
    return jobs.earliest();
}
bool api_client_schedule_due(){
    return scheduled_slot(millis())>=0 && schedule_allowed();
}
void api_client_tick(bool check_schedule){
    if(power_is_asleep())return;
    record_finished();
    static uint32_t last_attempt=0;
    if(!initialized){auto now=millis();if(last_attempt&&now-last_attempt<5000)return;last_attempt=now?now:1;init_profiles();}
    if(!check_schedule)return;
    const auto now=millis();
    const int i=scheduled_slot(now);
    if(i<0 || !schedule_allowed())return;
    due[i]=now+interval[i]*60000;
    api_client_run(i);
}
ApiClientStatus api_client_status(){
    ApiClientStatus r;r.slot=last_slot.load();r.http=last_http.load();r.bytes=last_bytes.load();r.running=api_client_running();
    switch(state.load()){case Run::Working:r.text="Running";break;case Run::Ok:r.text="Completed";break;case Run::Failed:r.text="Failed";break;case Run::Denied:r.text="Denied / unavailable";break;case Run::Cancelled:r.text="Cancelled";break;case Run::Simulated:r.text="Simulated only";break;default:break;}
    return r;
}

unsigned api_client_history_count(){record_finished();return history_used;}
bool api_client_history_get(unsigned newest,ApiClientHistory& out){record_finished();if(newest>=history_used)return false;out=history[(history_head+history_capacity-1-newest)%history_capacity];return true;}
