#include "json_session.h"
#include "manager_service.h"
#include "manager_screen.h"
#include "platform_hooks.h"
#include "lvgl_renderer.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "stealth.h"
#include "event_manager.h"
#include "io_backend.h"
#include <atomic>
#include <memory>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
void clock_screen_show();
namespace {
using namespace twatch::addons;
struct Session {
    twatch::sdk::Transport transport;
    twatch::sdk::LvglRenderer renderer{transport,clock_screen_show};
    ui::Engine engine{transport};
    lv_obj_t* start_screen=nullptr;
    twatch::sdk::FirmwareIo io;
    bool lua=false,needs_io=false;
    const char* error=nullptr;
#ifndef TWATCH_SIMULATOR
    TaskHandle_t worker=nullptr;
    std::atomic<bool> stopping{false},joined{false};
    static void work(void* arg){
        auto* s=static_cast<Session*>(arg);
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            if(s->stopping.load(std::memory_order_acquire))break;
            s->transport.worker_poll(s->io);
        }
        s->joined.store(true,std::memory_order_release); // no session accesses after ACK
        vTaskDelete(nullptr);
    }
    bool start_worker(){
        return xTaskCreatePinnedToCore(work,"addon_lua_io",12288,this,1,&worker,0)==pdPASS;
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
std::unique_ptr<Session> session;
lv_obj_t* origin=nullptr; // UI-only, used for equality, never dereferenced
bool pending=false;
bool visible(){return !power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!stealth_active()&&!power_shutting_down();}
}
bool json_launch_request(const char* ref){
    using namespace twatch::addons;
    if(!ref||!tool_reference(ref)||!ui_task_is_owner()||!visible())return false;
    if(pending)return true; // already opening; consume repeat taps
    if(session||manager_busy())return false;
    // Only known enabled, compatible JSON/Lua tools claim a route. Dormant
    // layout references fall back to built-in navigation.
    std::string_view r(ref);r.remove_prefix(6);auto slash=r.find('/');
    const auto& view=manager_view();
    if(!view.ready){manager_start({Action::Load});return false;}
    bool eligible=false;
    for(auto& p:view.installed.packages)if(p.id==r.substr(0,slash)&&p.valid&&compatible(p.manifest,Compatibility{}))
        for(auto& t:p.manifest.tools)if(t.id==r.substr(slash+1)&&(t.runtime==Json||t.runtime==Lua))
            for(auto& c:p.choices)if(c.id==t.id&&c.enabled)eligible=true;
    if(!eligible)return false;
    Request job{Action::OpenJson};job.value=ref;
    if(!manager_start(std::move(job)))return false;
    origin=lv_screen_active();pending=true;return true;
}
void json_launch_cancel(){
    if(pending){manager_cancel();pending=false;origin=nullptr;}
}
bool json_launch_back(){if(!pending)return false;json_launch_cancel();return true;}
void json_launch_completed(){
    using namespace twatch::addons;
    auto launch=manager_take_launch();
    if(!pending)return;
    bool allowed=visible()&&origin==lv_screen_active()&&!session;
    pending=false;origin=nullptr;
    if(!allowed)return;
    if(!launch){addon_manager_launch_failed("Add-on could not be opened");return;}
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<sizeof(Session)+65536 ||
       (!launch->script.empty()&&heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<32768+(launch->granted&(TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS)?12288:0))){
        addon_manager_launch_failed("Not enough memory for add-on");return;
    }
#endif
    auto s=std::unique_ptr<Session>(new(std::nothrow) Session);
    if(!s){addon_manager_launch_failed("Not enough memory for add-on");return;}
    if(!addon_sdk_attach(s->transport,s->renderer)){
        addon_manager_launch_failed("Another tool is active");return;
    }
    s->lua=!launch->script.empty();
    s->needs_io=s->lua&&(launch->granted&(TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS));
    if(s->engine.start(std::move(*launch))!=TW_OK){
        addon_sdk_detach();addon_manager_launch_failed("Add-on start failed");return;
    }
    s->start_screen=lv_screen_active();
    if(s->needs_io&&!s->start_worker()){s->error="Could not start add-on I/O worker";s->transport.request_exit();}
    session=std::move(s);manager_runtime_busy(true);
}
bool json_background_running(){
    return session&&session->engine.active()&&session->transport.background_active();
}
void json_background_stop(){
    if(json_background_running()&&ui_task_is_owner())session->transport.request_exit();
}
void json_session_dispatch(uint64_t now){
    if(!session)return;
    if(session->transport.foreground_active()&&!session->transport.runtime.ui.detaching(session->engine.owner())&&!session->renderer.has_scene()&&lv_screen_active()!=session->start_screen)session->transport.request_exit();
    session->engine.tick(now);session->io_tick();
    if(!session->engine.active()&&session->transport.quiescent()){
        // Cleanup has been ACKed; no renderer callback references this owner.
        if(session->join_worker()&&addon_sdk_detach()){
            auto* error=session->error?session->error:session->engine.error();
            session.reset();manager_runtime_busy(false);
            if(error&&visible())addon_manager_launch_failed(error);
        }
    }
}
