#include "manager_screen.h"
#include "json_session.h"
#include "manager_service.h"
#include "platform_hooks.h"
#include "lvgl_renderer.h"
#include "cache_adapter.h"
#include "event_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "map_screen.h"
#include "map_search_screen.h"
#include "map_saved_places_screen.h"
#include "map_manager_screen.h"
#include "tools_screen.h"
#include <Arduino.h>
#include <array>
#ifndef TWATCH_SIMULATOR
#include <esp_timer.h>
#endif
using namespace twatch::sdk;
namespace {
// UI-owned attachment, no cross-task raw reads; all inter-task communication
// is via Transport. Manager owns the instance until all contexts have joined.
struct Attachment {
    Transport* host=nullptr;
    LvglRenderer* renderer=nullptr;
    uint64_t last=0;
    bool published=false,hidden=true;
};
std::array<Attachment,3> hosts{};
#ifdef TWATCH_SIMULATOR
bool sdk_enabled=true; // UI-owned, session-only simulator setting
#endif
bool any_hosts(){for(auto& a:hosts)if(a.host)return true;return false;}
void hide(Attachment& a,bool locked){
    if(!a.host)return;
    auto& t=*a.host;
    // PIN/lock may replace the active app screen. Retire its scene safely,
    // keeping only explicitly approved background work.
    if(a.renderer->maps_handoff()&&locked)t.request_exit();
    if(locked&&t.foreground_active()){
        auto owner=t.runtime.ui.foreground();
        if(!t.runtime.ui.detaching(owner)&&
           (!t.runtime.background_work(owner)||t.runtime.background_detach(owner,true)!=TW_OK))t.request_exit();
    }
    t.ui_visibility(false);
    if(!a.hidden)a.renderer->conceal();
    a.hidden=true;
}
}
bool addon_sdk_enabled(){
#ifdef TWATCH_SIMULATOR
    return sdk_enabled;
#else
    return true;
#endif
}
#ifdef TWATCH_SIMULATOR
void addon_sdk_set_enabled(bool enabled){
    if(!ui_task_is_owner()||sdk_enabled==enabled)return;
    sdk_enabled=enabled;
    if(!enabled){
        json_background_stop();
        json_launch_cancel();
        twatch::addons::manager_cancel();
        for(auto& a:hosts)if(a.host)a.host->request_exit();
        addon_manager_screen_close();
    }
    tools_screen_apply_layout();
}
#endif
uint64_t addon_sdk_monotonic_ms(){
#ifdef TWATCH_SIMULATOR
    return lv_tick_get(); // simulator clock; wrap tested separately
#else
    return uint64_t(esp_timer_get_time()/1000);
#endif
}
bool addon_sdk_attach(Transport& t,LvglRenderer& r){
    if(!addon_sdk_enabled()||!ui_task_is_owner()||power_shutting_down()||!t.quiescent()||t.shutdown_requested())return false;
    for(auto& a:hosts)if(a.host==&t)return false;
    for(auto& a:hosts)if(!a.host){
        a={&t,&r,0,false,true};
        const bool visible=!power_screen_locked()&&!pin_lock_active()&&!power_screen_off();
        t.ui_visibility(visible);a.hidden=!visible;return true;
    }
    return false;
}
bool addon_sdk_detach(Transport& t){
    if(!ui_task_is_owner()||!t.quiescent())return false;
    for(auto& a:hosts)if(a.host==&t){a={};return true;}
    return false;
}
bool addon_sdk_detach(){
    if(!ui_task_is_owner())return false;
    Attachment* one=nullptr;
    for(auto& a:hosts)if(a.host){if(one)return false;one=&a;}
    return !one||addon_sdk_detach(*one->host);
}
void addon_sdk_power_hidden(bool locked){
    recent_tools_cycle_addon_suspend();
    json_launch_cancel(); // only foreground launch cancellation
    for(auto& a:hosts)hide(a,locked);
}
void addon_sdk_ui_tick(){
    if(!ui_task_is_owner())return;
    addon_manager_screen_tick();
    json_autostart_tick();
    const bool locked=power_screen_locked()||pin_lock_active();
    if(locked||power_screen_off()||power_shutting_down())addon_sdk_power_hidden(locked);
    else for(auto& a:hosts)if(a.host){
        a.hidden=false;
        if(a.renderer->maps_handoff()){if(!map_screen_addon_session())a.host->request_exit();a.host->ui_visibility(false);continue;}
        if(a.renderer->has_scene()&&!a.renderer->scene_active()&&
           !a.host->runtime.ui.detaching(a.host->runtime.ui.foreground()))a.host->request_exit();
        a.host->ui_visibility(true);
    }
    auto now=addon_sdk_monotonic_ms();
    json_session_dispatch(now);
    for(auto& a:hosts)if(a.host){
        a.renderer->set_now(now);a.host->ui_poll(*a.renderer);
        if(!a.published||now-a.last>=1000){
            if(a.host->publish(firmware_cached_samples(now,millis()))){a.published=true;a.last=now;}
        }
    }
    recent_tools_cycle_addon_tick();
}
bool addon_sdk_handle_back(bool physical_back){
    if(json_launch_back())return true;
    if(!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&addon_manager_screen_back())return true;
    if(power_screen_off()||power_screen_locked()||pin_lock_active())return false;
    for(auto& a:hosts)if(a.host&&a.host->foreground_active()&&!a.renderer->maps_handoff()){
        if(a.renderer->dismiss_keyboard())return true;
        if(physical_back)recent_tools_cycle_addon_back();
        a.host->request_back();return true;
    }
    return false;
}
bool addon_sdk_request_home(){
    if(power_screen_off()||power_screen_locked()||pin_lock_active())return false;
    if(json_launch_back())return true;
    for(auto& a:hosts)if(a.host&&a.host->foreground_active()&&!a.renderer->maps_handoff()){
        a.host->request_exit();return true;
    }
    return false;
}
bool addon_sdk_sleep_blocked(){return twatch::addons::manager_working()||any_hosts();}
bool addon_sdk_shutdown_poll(){
    json_background_stop(); // cancel queued starts and all detached services
    json_launch_cancel();
    if(twatch::addons::manager_working()){
        twatch::addons::manager_cancel();
#ifdef TWATCH_SIMULATOR
        twatch::addons::manager_poll();
#endif
        return false;
    }
    for(auto& a:hosts)if(a.host){hide(a,false);a.host->shutdown(true);}
    json_session_dispatch(addon_sdk_monotonic_ms());
    for(auto& a:hosts)if(a.host)a.host->ui_poll(*a.renderer);
    return !any_hosts();
}

bool addon_sdk_foreground_screen_active(){for(auto& a:hosts)if(a.host&&a.renderer->scene_active())return true;return false;}

bool addon_sdk_maps_return(){if(!ui_task_is_owner()||power_screen_locked()||power_screen_off()||pin_lock_active())return false;for(auto& a:hosts)if(a.host&&a.renderer->maps_handoff())return a.renderer->return_from_maps();return false;}
