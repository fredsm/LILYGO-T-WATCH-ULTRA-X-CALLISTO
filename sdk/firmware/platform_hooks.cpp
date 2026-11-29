#include "manager_screen.h"
#include "json_session.h"
#include "manager_service.h"
#include "platform_hooks.h"
#include "lvgl_renderer.h"
#include "cache_adapter.h"
#include "event_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "stealth.h"
#include <Arduino.h>
#ifndef TWATCH_SIMULATOR
#include <esp_timer.h>
#endif
using namespace twatch::sdk;
namespace {
// UI-owned attachment, no cross-task raw reads; all inter-task communication
// is via Transport. Manager owns the instance until all contexts have joined.
Transport* host=nullptr;
LvglRenderer* renderer=nullptr;
uint64_t last=0;
bool published=false,hidden=true;
}
uint64_t addon_sdk_monotonic_ms(){
#ifdef TWATCH_SIMULATOR
    return lv_tick_get(); // simulator clock; wrap tested separately
#else
    return uint64_t(esp_timer_get_time()/1000);
#endif
}
bool addon_sdk_attach(Transport& t,LvglRenderer& r){
    if(!ui_task_is_owner()||host||power_shutting_down()||!t.quiescent()||t.shutdown_requested())return false;
    host=&t;renderer=&r;published=false;hidden=true;
    const bool visible=!power_screen_locked()&&!pin_lock_active()&&!stealth_active()&&!power_screen_off();
    host->ui_visibility(visible);hidden=!visible;return true;
}
bool addon_sdk_detach(){
    if(!ui_task_is_owner())return false;
    if(host&&!host->quiescent())return false;
    host=nullptr;renderer=nullptr;return true;
}
void addon_sdk_power_hidden(bool locked){
    json_launch_cancel();
    if(!host)return;
    host->ui_visibility(false);
    if(!hidden)renderer->conceal();
    hidden=true;
    if(locked&&host->foreground_active())host->request_exit();
}
void addon_sdk_ui_tick(){
    if(!ui_task_is_owner())return;
    addon_manager_screen_tick();
    if(!host)return;
    const bool locked=power_screen_locked()||pin_lock_active()||stealth_active();
    if(locked||power_screen_off()||power_shutting_down())addon_sdk_power_hidden(locked);
    else{
        hidden=false;
        if(renderer->has_scene()&&!renderer->scene_active())host->request_exit();
        host->ui_visibility(true);
    }
    auto now=addon_sdk_monotonic_ms();
    json_session_dispatch(now);
    if(!host)return;
    renderer->set_now(now);host->ui_poll(*renderer);
    if(!published||now-last>=1000){
        if(host->publish(firmware_cached_samples(now,millis()))){published=true;last=now;}
    }
}
bool addon_sdk_handle_back(){
    if(json_launch_back())return true;
    if(!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!stealth_active()&&addon_manager_screen_back())return true;
    if(!host||!host->foreground_active())return false;
    if(power_screen_off()||power_screen_locked()||pin_lock_active()||stealth_active())return false;
    if(renderer->dismiss_keyboard())return true;
    host->request_back();return true;
}
bool addon_sdk_sleep_blocked(){
    // Conservative until Phase 3/4 implement suspend/resume for engines. An
    // active session may have queued or executing work not visible to UI yet.
    return twatch::addons::manager_working()||(host&&(!host->quiescent()||host->activity_pending()));
}
bool addon_sdk_shutdown_poll(){
    json_launch_cancel();
    if(twatch::addons::manager_working()){
        twatch::addons::manager_cancel();
#ifdef TWATCH_SIMULATOR
        twatch::addons::manager_poll(); // deterministic worker must acknowledge cancellation
#endif
        return false;
    }
    if(!host)return true;
    addon_sdk_power_hidden(true);host->shutdown(true);
    json_session_dispatch(addon_sdk_monotonic_ms());
    if(!host)return true;
    host->ui_poll(*renderer);
    return host->quiescent();
}
