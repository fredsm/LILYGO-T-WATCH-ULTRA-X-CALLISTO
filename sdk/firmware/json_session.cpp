#include "../../src/task_policy.h"
#include "json_session.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "manager_service.h"
#include "manager_screen.h"
#include "platform_hooks.h"
#include "lvgl_renderer.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "event_manager.h"
#include "io_backend.h"
#include "maps_query_bridge.h"
#include <atomic>
#include <array>
#include <algorithm>
#include <vector>
#include <memory>
#include <new>
#ifndef TWATCH_SIMULATOR
#include "../../src/memory_manager.h"
#include <esp_bt.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
void clock_screen_show();
namespace {
using namespace twatch::addons;
struct Session {
#ifndef TWATCH_SIMULATOR
    static void* operator new(size_t bytes,const std::nothrow_t&) noexcept {
        return tw_memory::allocate(MemoryOwner::Addon,bytes);
    }
    static void operator delete(void* p) noexcept {tw_memory::release(MemoryOwner::Addon,p,sizeof(Session));}
    static void operator delete(void* p,const std::nothrow_t&) noexcept {operator delete(p);}
#endif
    std::string package,tool;
    std::vector<std::string> https_origins;
    bool endpoint(const tw_identity& id,const twatch::sdk::Authority& requested)const{
        if(package!=id.package_id||tool!=id.tool_id)return false;
        for(const auto& origin:https_origins){
            twatch::sdk::Authority a{};
            if(twatch::sdk::https_origin(origin,a)&&!strcmp(a.host,requested.host)&&a.port==requested.port)return true;
        }
        return false;
    }
    twatch::sdk::Transport transport{[this](const auto& id,const auto& a){return endpoint(id,a);}};
    twatch::sdk::LvglRenderer renderer{transport,[](){recent_tools_cycle_addon_returned();clock_screen_show();}};
    twatch::sdk::MapsQueryBridge maps_queries{transport.runtime};
    ui::Engine engine{transport};
    lv_obj_t* start_screen=nullptr;
    twatch::sdk::FirmwareIo io{[this](const auto& id,const auto& a){return endpoint(id,a);}};
    bool lua=false,needs_io=false;
    std::string reference;
    const char* error=nullptr;
#ifndef TWATCH_SIMULATOR
    TaskHandle_t worker=nullptr;
    std::atomic<bool> stopping{false},joined{false};
    static void work(void* arg){
        tw_memory::stack_enter(MemoryOwner::Addon,12288);
        auto* s=static_cast<Session*>(arg);
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            if(s->stopping.load(std::memory_order_acquire))break;
            s->transport.worker_poll(s->io);
        }
        tw_memory::stack_leave(MemoryOwner::Addon,12288);
        s->joined.store(true,std::memory_order_release); // no session accesses after ACK
        vTaskDelete(nullptr);
    }
    bool start_worker(){
        wifi_mode_t mode;
        bool idle=esp_wifi_get_mode(&mode)!=ESP_OK&&esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE;
        if(!tw_memory::optional_stack_ready(12288,idle))return false;
        return watch_tasks::start_background(work,"addon_lua_io",12288,this,&worker)==pdPASS;
    }
    bool join_worker(){
        if(!worker)return true;
        if(!stopping.exchange(true))xTaskNotifyGive(worker);
        return joined.load(std::memory_order_acquire);
    }
#else
    bool start_worker(){return true;}
    bool join_worker(){return true;}
#endif
    void io_tick(){
        if(!needs_io||!transport.io_work_pending())return;
#ifdef TWATCH_SIMULATOR
        transport.worker_poll(io);
#else
        if(worker&&!stopping.load())xTaskNotifyGive(worker);
#endif
    }
};
constexpr unsigned max_sessions=3;
std::array<std::unique_ptr<Session>,max_sessions> sessions;
lv_obj_t* origin=nullptr;
std::string pending_ref;
bool pending_background=false;
unsigned revision=0;
std::string error_ref,error_message;
bool boot_requested=false,boot_loading=false,boot_scanned=false;
std::vector<std::string> boot_queue;
bool visible(){return !power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!power_shutting_down();}
bool foreground_busy(){for(auto& s:sessions)if(s&&s->transport.foreground_active())return true;return false;}
bool exists(const std::string& ref){for(auto& s:sessions)if(s&&s->reference==ref)return true;return false;}
std::unique_ptr<Session>* free_slot(){for(auto& s:sessions)if(!s)return &s;return nullptr;}
bool eligible(const std::string& ref,bool bg){
    if(!tool_policy_enabled(ref.c_str()))return false;
    std::string_view r(ref);r.remove_prefix(6);auto slash=r.find('/');
    const auto& view=manager_view();
    if(!view.ready)return false;
    for(auto& p:view.installed.packages)if(p.id==r.substr(0,slash)&&p.valid&&compatible(p.manifest,Compatibility{}))
        for(auto& t:p.manifest.tools)if(t.id==r.substr(slash+1)&&(t.runtime==Json||t.runtime==Lua))
            for(auto& c:p.choices)if(c.id==t.id&&c.enabled)
                return !bg||(t.runtime==Lua&&(c.granted&TW_PERM_BACKGROUND));
    return false;
}
bool launch_request(const char* ref,bool bg){
    if(!addon_sdk_enabled()||!ref||!tool_reference(ref)||!tool_policy_enabled(ref)||!ui_task_is_owner()||power_shutting_down()||(!bg&&!visible()))return false;
    if(!pending_ref.empty())return pending_ref==ref&&pending_background==bg;
    if(exists(ref)||!free_slot()||(!bg&&foreground_busy())||manager_busy())return false;
    if(!eligible(ref,bg)){
        if(!manager_view().ready)manager_start({Action::Load});
        return false;
    }
    Request job{Action::OpenJson};job.value=ref;
    if(!manager_start(std::move(job)))return false;
    if(error_ref==ref){error_ref.clear();error_message.clear();}
    pending_ref=ref;pending_background=bg;origin=bg?nullptr:lv_screen_active();++revision;
    return true;
}
void report(const char* message,bool background,const std::string& ref={}){
    // A startup failure never navigates away from the clock/PIN/other tool.
    if(!message||!*message)return;
    if(background){error_ref=ref;error_message=message;++revision;}
    else if(visible())addon_manager_launch_failed(message);
}
}
bool json_launch_request(const char* ref){return launch_request(ref,false);}
bool json_background_start(const char* ref){return visible()&&launch_request(ref,true);}
void json_launch_cancel(){
    if(!pending_ref.empty()&&!pending_background){
        manager_cancel();pending_ref.clear();origin=nullptr;++revision;
    }
}
bool json_launch_back(){
    if(pending_ref.empty()||pending_background)return false;
    json_launch_cancel();return true;
}
void json_launch_completed(){
    using namespace twatch::addons;
    auto launch=manager_take_launch();
    if(manager_view().action!=Action::OpenJson||pending_ref.empty())return;
    auto ref=std::move(pending_ref);pending_ref.clear();
    const bool bg=pending_background;pending_background=false;
    bool allowed=addon_sdk_enabled()&&tool_policy_enabled(ref.c_str())&&!power_shutting_down()&&(bg||(visible()&&origin==lv_screen_active()&&!foreground_busy()));
    origin=nullptr;++revision;
    auto* slot=free_slot();
    if(!allowed||!slot||exists(ref))return;
    if(!launch|| (bg&&(launch->script.empty()||!(launch->granted&TW_PERM_BACKGROUND)))){
        report("Add-on could not be opened",bg,ref);return;
    }
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<sizeof(Session) ||
       (!launch->script.empty()&&heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<32768+(launch->granted&(TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS)?12288:0))||
       (!launch->script.empty()&&heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<size_t(launch->heap_kib)*1024+65536)){
        report("Not enough memory for add-on",bg,ref);return;
    }
#endif
    auto s=std::unique_ptr<Session>(new(std::nothrow) Session);
    if(!s){report("Not enough memory for add-on",bg,ref);return;}
    if(!addon_sdk_attach(s->transport,s->renderer)){report("Another tool is active",bg,ref);return;}
    s->package=launch->package;s->tool=launch->tool;s->https_origins=std::move(launch->https_origins);
    s->reference=ref;s->lua=!launch->script.empty();
    s->needs_io=s->lua&&(launch->granted&(TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS));
    if(s->engine.start(std::move(*launch),bg)!=TW_OK){
        addon_sdk_detach(s->transport);report("Add-on start failed",bg,ref);return;
    }
    s->start_screen=lv_screen_active();
    if(s->needs_io&&!s->start_worker()){s->error="Could not start add-on I/O worker";s->transport.request_exit();}
    *slot=std::move(s);manager_runtime_busy(true);++revision;
}
bool json_background_running(const char* ref){
    for(auto& s:sessions)if(s&&s->engine.active()&&s->transport.background_active()&&(!ref||s->reference==ref))return true;
    return false;
}
bool json_background_pending(const char* ref){
    return ref&&((pending_background&&pending_ref==ref)||std::find(boot_queue.begin(),boot_queue.end(),ref)!=boot_queue.end());
}
const char* json_background_error(const char* ref){
    return ref&&error_ref==ref?error_message.c_str():nullptr;
}
unsigned json_background_count(){
    unsigned n=0;for(auto& s:sessions)if(s&&s->engine.active()&&s->transport.background_active())++n;return n;
}
bool json_sessions_active(){for(auto& s:sessions)if(s)return true;return false;}
unsigned json_session_revision(){return revision;}
void json_background_stop(const char* ref){
    if(!ui_task_is_owner())return;
    if(!ref){boot_queue.clear();if(boot_requested||boot_loading||boot_scanned){boot_requested=false;boot_scanned=true;}}
    else boot_queue.erase(std::remove(boot_queue.begin(),boot_queue.end(),ref),boot_queue.end());
    ++revision;
    if(!pending_ref.empty()&&pending_background&&(!ref||pending_ref==ref)){
        manager_cancel();pending_ref.clear();pending_background=false;++revision;
    }
    for(auto& s:sessions)if(s&&(s->transport.background_active()||s->transport.runtime.ui.detaching(s->engine.owner()))&&(!ref||s->reference==ref))s->transport.request_exit();
}
// Stop both foreground and background execution, including queued autostart.
void json_tool_stop(const char* ref){
    if(!ref||!ui_task_is_owner())return;
    json_background_stop(ref);
    if(!pending_ref.empty()&&pending_ref==ref)json_launch_cancel();
    for(auto& s:sessions)if(s&&s->reference==ref)s->transport.request_exit();
    ++revision;
}
void json_session_dispatch(uint64_t now){
    for(auto& s:sessions)if(s){
        const bool bg=s->transport.background_active();
        if(!tool_policy_enabled(s->reference.c_str()))s->transport.request_exit();
        if(s->transport.foreground_active()&&!s->transport.runtime.ui.detaching(s->engine.owner())&&!s->renderer.has_scene()&&lv_screen_active()!=s->start_screen)s->transport.request_exit();
        s->maps_queries.tick(visible()&&s->renderer.scene_active()&&!s->transport.host_exit_requested()&&!s->transport.shutdown_requested());
        s->engine.tick(now);s->io_tick();
        if(bg!=s->transport.background_active())++revision;
        if(!s->engine.active()&&s->transport.quiescent()&&s->join_worker()&&addon_sdk_detach(s->transport)){
            auto error=s->error?s->error:s->engine.error();
            auto ref=s->reference;s.reset();++revision;report(error,bg,ref);
        }
    }
    manager_runtime_busy(json_sessions_active());
}
void json_autostart_begin(){if(addon_sdk_enabled()&&!boot_scanned)boot_requested=true;}
void json_autostart_tick(){
    if(!addon_sdk_enabled()||!boot_requested||power_shutting_down()||manager_busy()||!pending_ref.empty())return;
    if(!boot_scanned){
        if(!boot_loading){
            boot_loading=manager_start({Action::Load});return;
        }
        boot_scanned=true;
        const auto& v=manager_view();
        if(!v.ready||!v.trusted){boot_requested=false;return;}
        for(auto& p:v.installed.packages)if(p.valid)for(auto& c:p.choices)if(c.auto_start&&c.enabled){
            std::string ref="addon:"+p.id+"/"+c.id;
            if(eligible(ref,true)&&boot_queue.size()<max_auto_start)boot_queue.push_back(std::move(ref));
        }
    }
    if(boot_queue.empty()){boot_requested=false;return;}
    if(!free_slot()){boot_queue.clear();boot_requested=false;return;}
    auto ref=boot_queue.front();boot_queue.erase(boot_queue.begin());
    if(!launch_request(ref.c_str(),true))report("Auto-start skipped (busy or unavailable)",true,ref);
    // Once per boot, no crash/retry loop.
}
