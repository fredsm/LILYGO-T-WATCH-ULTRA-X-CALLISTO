#include "json_session.h"
#include "manager_service.h"
#include "manager_screen.h"
#include "platform_hooks.h"
#include "lvgl_renderer.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "stealth.h"
#include "event_manager.h"
#include <memory>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_heap_caps.h>
#endif
void clock_screen_show();
namespace {
using namespace twatch::addons;
struct Session {
    twatch::sdk::Transport transport;
    twatch::sdk::LvglRenderer renderer{transport,clock_screen_show};
    ui::Engine engine{transport};
    lv_obj_t* start_screen=nullptr;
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
    // Only known enabled, compatible JSON tools claim a route. Dormant
    // layout references fall back to built-in navigation.
    std::string_view r(ref);r.remove_prefix(6);auto slash=r.find('/');
    const auto& view=manager_view();
    if(!view.ready){manager_start({Action::Load});return false;}
    bool eligible=false;
    for(auto& p:view.installed.packages)if(p.id==r.substr(0,slash)&&p.valid&&compatible(p.manifest,Compatibility{}))
        for(auto& t:p.manifest.tools)if(t.id==r.substr(slash+1)&&t.runtime==Json)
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
    if(!launch){addon_manager_launch_failed("JSON UI could not be opened");return;}
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<sizeof(Session)+65536){
        addon_manager_launch_failed("Not enough memory for JSON UI");return;
    }
#endif
    auto s=std::unique_ptr<Session>(new(std::nothrow) Session);
    if(!s){addon_manager_launch_failed("Not enough memory for JSON UI");return;}
    if(!addon_sdk_attach(s->transport,s->renderer)){
        addon_manager_launch_failed("Another tool is active");return;
    }
    if(s->engine.start(std::move(*launch))!=TW_OK){
        addon_sdk_detach();addon_manager_launch_failed("JSON UI start failed");return;
    }
    s->start_screen=lv_screen_active();session=std::move(s);manager_runtime_busy(true);
}
void json_session_dispatch(uint64_t now){
    if(!session)return;
    if(!session->renderer.has_scene()&&lv_screen_active()!=session->start_screen)session->transport.request_exit();
    session->engine.tick(now);
    if(!session->engine.active()&&session->transport.quiescent()){
        // Cleanup has been ACKed; no renderer callback references this owner.
        if(addon_sdk_detach()){
            session.reset();manager_runtime_busy(false);
        }
    }
}
