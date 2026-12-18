#include "../wifi_audit_screen.h"
#pragma once
#include "panel.hpp"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include "../power_manager.h"
#include "../pin_lock_screen.h"
#include "clock.hpp"
#include "navigation.hpp"
#include "../gps_screen.h"
#include "../wifi_radio_screen.h"
#include "../lora_screen.h"
#include "../wardriver_screen.h"
#include "../meshtastic_screen.h"
#include "../tools_screen.h"
#include "../time_screen.h"
#include "../settings_screen.h"
#include "../send_message_screen.h"
#include "keyboard.hpp"
#include "mock/LilyGoLib.h"
#include <functional>
#include <vector>
#include <cstdio>
namespace sim {
// Drives the same SDL event queue as real mouse/keyboard input, in CI only.
class DesktopTest {
    std::vector<std::function<void()>> steps;
    size_t position=0;
    Uint32 watch_id;
    HardwarePanel& panel;
    static lv_obj_t* find(lv_obj_t* root,const lv_obj_class_t* type,const char* text=nullptr){
        if(lv_obj_check_type(root,type)&&(!text||!std::strcmp(lv_label_get_text(root),text)))return root;
        for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* r=find(lv_obj_get_child(root,i),type,text))return r;
        return nullptr;
    }
    void wait(int n=3){while(n--)steps.push_back([]{});}
    void check(std::function<bool()> condition,const char* name){steps.push_back([this,condition,name]{bool pass=condition();std::printf("SDL %s: %s\n",name,pass?"PASS":"FAIL");std::fflush(stdout);ok&=pass;});}
    void key(SDL_Keycode code,Uint32 id){for(auto type:{SDL_KEYDOWN,SDL_KEYUP})steps.push_back([=]{SDL_Event e{};e.type=type;e.key.windowID=id;e.key.keysym.sym=code;SDL_PushEvent(&e);});wait();}
    void sample(Uint32 id,int x,int y,int type){steps.push_back([=]{SDL_Event e{};e.type=type;if(type==SDL_MOUSEMOTION){e.motion.windowID=id;e.motion.x=x;e.motion.y=y;}else{e.button.windowID=id;e.button.button=SDL_BUTTON_LEFT;e.button.x=x;e.button.y=y;}SDL_PushEvent(&e);});}
    void swipe(int x,int y,int dx,int dy){sample(watch_id,x,y,SDL_MOUSEBUTTONDOWN);for(int i=1;i<=8;++i)sample(watch_id,x+dx*i/8,y+dy*i/8,SDL_MOUSEMOTION);sample(watch_id,x+dx,y+dy,SDL_MOUSEBUTTONUP);wait(16);}
    void tap_panel(lv_obj_t* object){
        for(auto type:{SDL_MOUSEBUTTONDOWN,SDL_MOUSEBUTTONUP})steps.push_back([this,object,type]{lv_obj_update_layout(object);lv_area_t a;lv_obj_get_coords(object,&a);SDL_Event e{};e.type=type;e.button.windowID=panel.id();e.button.button=SDL_BUTTON_LEFT;e.button.x=a.x1+8;e.button.y=(a.y1+a.y2)/2;SDL_PushEvent(&e);});
        wait();
    }
public:
    bool ok=true;
    DesktopTest(SDL_Window* watch,HardwarePanel& p):watch_id(SDL_GetWindowID(watch)),panel(p){
        auto home=[](){return lv_screen_active()==create_clock();};
        check(home,"starts on original clock");check([]{return hardware.watch.brightness()==255;},"full brightness default");
        key(SDLK_F2,watch_id);check(wifi_radio_screen_is_active,"F2 opens Wi-Fi");key(SDLK_F4,watch_id);check(home,"F4 returns home");
        swipe(330,250,-240,0);check(tool_shortcuts_active,"left opens tool shortcuts");
        swipe(330,250,-240,0);check(time_screen_is_active,"favorites left opens Time");
        // The rounded AMOLED mask rejects a contact starting in a black corner.
        swipe(25,12,300,0);check(time_screen_is_active,"masked corner cannot start a swipe");
        swipe(55,12,300,0);check(tool_shortcuts_active,"Time returns to shortcuts");
        swipe(80,250,240,0);check(home,"shortcuts return home");
        key(SDLK_F2,watch_id);check(wifi_radio_screen_is_active,"Power enters radio chain");
        steps.push_back([this]{SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=watch_id;e.key.keysym.sym=SDLK_F3;SDL_PushEvent(&e);});
        wait(80);check(home,"Back held 1.5s returns home");
        steps.push_back([this]{SDL_Event e{};e.type=SDL_KEYUP;e.key.windowID=watch_id;e.key.keysym.sym=SDLK_F3;SDL_PushEvent(&e);});
        wait();check(home,"release after long Back does not navigate");
        key(SDLK_F2,watch_id);check(wifi_radio_screen_is_active,"Power enters Wi-Fi");
        key(SDLK_F2,watch_id);check(gps_screen_is_active,"Power advances to GPS");
        swipe(55,12,300,0);check(lora_screen_is_active,"radio right swipe advances");
        swipe(355,12,-300,0);check(gps_screen_is_active,"radio left swipe goes back");
        swipe(205,10,0,160);check(quick_controls_active,"top edge opens Quick Controls from GPS");
        swipe(205,491,0,-160);check([]{return !quick_controls_active()&&gps_screen_is_active();},"dismiss restores GPS");
        swipe(205,491,0,-160);check(home,"bottom edge returns directly to clock");
        swipe(205,491,0,-160);check(home,"bottom edge on clock stays home");
        swipe(80,250,240,0);check(meshtastic_screen_is_active,"right opens mesh");swipe(355,12,-300,0);check(home,"mesh returns home");
        swipe(205,100,0,240);check(quick_controls_active,"down opens quick controls");
        sample(watch_id,115,425,SDL_MOUSEBUTTONDOWN);sample(watch_id,115,425,SDL_MOUSEBUTTONUP);wait();
        check(settings_screen_is_active,"quick Settings shortcut opens settings");key(SDLK_F4,watch_id);
        swipe(205,100,0,240);swipe(5,400,0,-300);check(home,"quick controls returns home");
        swipe(205,330,0,-240);check(tools_screen_is_active,"up opens tools");
        steps.push_back([this]{auto* label=find(lv_screen_active(),&lv_label_class,"WiFi Audit");if(!label){ok=false;return;}lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);});wait();
        // F3 is the physical Back button; F4 is the simulator-only Home shortcut.
        check(wifi_audit_screen_is_active,"Tools opens WiFi Audit");key(SDLK_F3,watch_id);check(tools_screen_is_active,"WiFi Audit returns to Tools");
#ifdef TWATCH_ADDON_SDK
        check([this]{auto* label=find(lv_screen_active(),&lv_label_class,"Add-on Manager");return addon_sdk_enabled()&&lv_obj_has_state(panel.sdk,LV_STATE_CHECKED)&&label&&!lv_obj_has_flag(lv_obj_get_parent(label),LV_OBJ_FLAG_HIDDEN);},"SDK enabled by default");
        tap_panel(panel.sdk);
        check([]{auto* label=find(lv_screen_active(),&lv_label_class,"Add-on Manager");return !addon_sdk_enabled()&&label&&lv_obj_has_flag(lv_obj_get_parent(label),LV_OBJ_FLAG_HIDDEN);},"panel SDK off hides manager");
        tap_panel(panel.sdk);
        check([]{auto* label=find(lv_screen_active(),&lv_label_class,"Add-on Manager");return addon_sdk_enabled()&&label&&!lv_obj_has_flag(lv_obj_get_parent(label),LV_OBJ_FLAG_HIDDEN);},"panel SDK on restores manager");
#endif

        // Match the current pinned management prefix, not the old pre-Recent
        // Tools / pre-Diagnostics layout. Validate visible siblings in order.
        check([]{
            const char* expected[]={"Recent Tools","Tools Manager","Layout Manager",
#ifdef TWATCH_ADDON_SDK
                "Add-on Manager",
#endif
                "Task Manager","Diagnostics","Memory Details","SD Manager","Date & Time","Time Tools"};
            auto* first=find(lv_screen_active(),&lv_label_class,expected[0]);if(!first)return false;
            auto* grid=lv_obj_get_parent(lv_obj_get_parent(first));
            unsigned position=0;
            for(unsigned i=0;i<lv_obj_get_child_count(grid)&&position<sizeof(expected)/sizeof(expected[0]);++i){
                auto* tile=lv_obj_get_child(grid,i);if(lv_obj_has_flag(tile,LV_OBJ_FLAG_HIDDEN))continue;
                auto* label=find(tile,&lv_label_class,expected[position]);
                if(!label){std::printf("Unexpected management tile at visible position %u (expected %s)\\n",position,expected[position]);return false;}
                ++position;
            }
            return position==sizeof(expected)/sizeof(expected[0]);
        },"current pinned management tools and Date & Time order");
        steps.push_back([this]{auto* label=find(lv_screen_active(),&lv_label_class,"Time Tools");if(!label){ok=false;return;}auto* tile=lv_obj_get_parent(label);lv_obj_send_event(tile,LV_EVENT_CLICKED,nullptr);});wait();
        check(time_screen_is_active,"Tools tile opens Time");swipe(5,80,0,300);check(time_screen_is_active,"Time vertical content swipe stays in Time");key(SDLK_F3,watch_id);check(tools_screen_is_active,"Time Back returns to Tools");
        swipe(5,80,0,300);check(tools_screen_is_active,"Tools vertical content swipe stays in Tools");swipe(205,491,0,-160);check(home,"tools bottom edge returns home");
        tap_panel(panel.battery);wait(60);
        check([]{char text[16];std::snprintf(text,sizeof(text),"%d%%",instance.pmu.getBatteryPercent());return instance.pmu.getBatteryPercent()<10&&find(create_clock(),&lv_label_class,text);},"panel battery updates original clock");
        tap_panel(panel.brightness);check([]{return hardware.watch.brightness()<20;},"panel brightness reaches renderer state");
        steps.push_back([]{instance.setBrightness(255);});wait();
        check([this]{return lv_slider_get_value(panel.brightness)==255;},"firmware brightness synchronizes panel");
        tap_panel(panel.charging);check([]{return instance.pmu.isCharging();},"panel charging reaches PMU");
        tap_panel(panel.gps);check([]{return !instance.gps.location.isValid();},"panel GPS loss reaches firmware");
        tap_panel(panel.sd);check([]{return !instance.isCardReady();},"panel SD removal reaches firmware");
        key(SDLK_F5,watch_id);check([]{return !hardware.watch.display_on();},"watch display off");
        sample(watch_id,90,530,SDL_MOUSEBUTTONDOWN);sample(watch_id,90,530,SDL_MOUSEBUTTONUP);wait();check(wifi_radio_screen_is_active,"physical Power works with display off");
        tap_panel(panel.display_on);check([]{return hardware.watch.display_on();},"panel wakes watch");
        key(SDLK_F2,panel.id());check(wifi_radio_screen_is_active,"panel keyboard isolated from watch");
        steps.push_back([this]{SDL_Event e{};e.type=SDL_WINDOWEVENT;e.window.windowID=panel.id();e.window.event=SDL_WINDOWEVENT_CLOSE;SDL_PushEvent(&e);});wait();
        check([this]{return (SDL_GetWindowFlags(panel.window)&SDL_WINDOW_HIDDEN)!=0;},"panel close hides only panel");
        key(SDLK_F6,watch_id);check([this]{return (SDL_GetWindowFlags(panel.window)&SDL_WINDOW_SHOWN)!=0;},"F6 reopens panel");
        key(SDLK_F4,watch_id);check(home,"home after panel interaction");
        key(SDLK_F1,watch_id);check([]{return find(lv_screen_active(),&lv_label_class,"T-Watch Ultra | SIMULATED DATA")!=nullptr;},"F1 opens screen catalog");
        key(SDLK_F4,watch_id);
        for(auto type:{SDL_FINGERDOWN,SDL_FINGERUP})steps.push_back([this,type]{SDL_Event e{};e.type=type;e.tfinger.windowID=watch_id;e.tfinger.fingerId=7;e.tfinger.x=90.0f/409;e.tfinger.y=530.0f/561;SDL_PushEvent(&e);});
        wait();check(wifi_radio_screen_is_active,"native finger taps physical Power");key(SDLK_F4,watch_id);
        steps.push_back([this]{send_message_screen_show();auto* label=find(lv_screen_active(),&lv_label_class,"+ Compose...");if(!label){ok=false;return;}lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);});wait();
        check(text_input_active,"original compose editor active");
        steps.push_back([this]{SDL_Event e{};e.type=SDL_TEXTINPUT;e.text.windowID=watch_id;std::strcpy(e.text.text,"pbM cafe");SDL_PushEvent(&e);});wait();
        check([]{auto* a=find(lv_screen_active(),&lv_textarea_class);return a&&!std::strcmp(lv_textarea_get_text(a),"pbM cafe");},"SDL text reaches firmware without shortcuts");
        key(SDLK_BACKSPACE,watch_id);
        check([]{auto* a=find(lv_screen_active(),&lv_textarea_class);return a&&!std::strcmp(lv_textarea_get_text(a),"pbM caf");},"SDL Backspace edits text");
        key(SDLK_ESCAPE,watch_id);check([]{return !text_input_active()&&send_message_screen_is_active();},"Escape cancels editor without quitting");
        key(SDLK_F4,watch_id);check(home,"final return to clock");
        steps.push_back([]{settings_screen_show();});wait();
        check([]{auto* l=find(lv_screen_active(),&lv_label_class,"CPU Frequency");if(!l)return false;auto* d=find(lv_obj_get_parent(l),&lv_dropdown_class);return d&&lv_dropdown_get_selected(d)==2&&getCpuFrequency()==240;},"CPU Frequency default 240 MHz");
        steps.push_back([this]{auto* l=find(lv_screen_active(),&lv_label_class,"CPU Frequency");if(!l){ok=false;return;}auto* d=find(lv_obj_get_parent(l),&lv_dropdown_class);lv_dropdown_set_selected(d,0);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([this]{return getCpuFrequency()==80&&std::strstr(lv_label_get_text(panel.summary),"CPU 80 MHz (simulated)");},"CPU setting reaches hardware panel");
        steps.push_back([this]{auto* d=find(lv_obj_get_parent(find(lv_screen_active(),&lv_label_class,"CPU Frequency")),&lv_dropdown_class);lv_dropdown_set_selected(d,2);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([]{return getCpuFrequency()==240;},"CPU setting restores 240 MHz");
        steps.push_back([this]{auto* d=find(lv_obj_get_parent(find(lv_screen_active(),&lv_label_class,"CPU Frequency")),&lv_dropdown_class);lv_dropdown_set_selected(d,3);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([this]{return cpuAutomaticEnabled()&&std::strstr(lv_label_get_text(panel.summary),"Auto, simulated");},"Auto CPU mode reaches hardware panel");
        steps.push_back([this]{lv_slider_set_value(panel.core1,85,LV_ANIM_OFF);lv_obj_send_event(panel.core1,LV_EVENT_VALUE_CHANGED,nullptr);});wait(28);
        check([]{return hardware.core_load[1]==85&&getCpuLoad(1)==85&&getCpuFrequency()==240;},"per-core simulated demand reaches governor");
        steps.push_back([this]{auto* d=find(lv_obj_get_parent(find(lv_screen_active(),&lv_label_class,"CPU Frequency")),&lv_dropdown_class);lv_dropdown_set_selected(d,2);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([]{return !cpuAutomaticEnabled()&&getCpuFrequency()==240;},"fixed CPU selection disables governor");
        check([]{auto* l=find(lv_screen_active(),&lv_label_class,"Screen Off Idle Timer");if(!l)return false;auto* d=find(lv_obj_get_parent(l),&lv_dropdown_class);return d&&lv_dropdown_get_selected(d)==0&&power_get_screenoff_timeout()==60000;},"Screen Off Idle Timer default 60 seconds");
        check([]{auto* l=find(lv_screen_active(),&lv_label_class,"Auto Lock Idle Timer");return l&&power_get_autolock_timeout()==300000;},"Auto Lock defaults to 300 seconds");
        steps.push_back([this]{auto* l=find(lv_screen_active(),&lv_label_class,"Screen Off Idle Timer");if(!l){ok=false;return;}auto* d=find(lv_obj_get_parent(l),&lv_dropdown_class);lv_dropdown_set_selected(d,1);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([]{return power_get_screenoff_timeout()==300000;},"300 seconds is five minutes");
        steps.push_back([this]{auto* d=find(lv_obj_get_parent(find(lv_screen_active(),&lv_label_class,"Screen Off Idle Timer")),&lv_dropdown_class);lv_dropdown_set_selected(d,2);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);});wait();
        check([]{return power_get_screenoff_timeout()==0;},"Never disables screen-off timer");
        steps.push_back([]{auto* d=find(lv_obj_get_parent(find(lv_screen_active(),&lv_label_class,"Screen Off Idle Timer")),&lv_dropdown_class);lv_dropdown_set_selected(d,0);lv_obj_send_event(d,LV_EVENT_VALUE_CHANGED,nullptr);power_note_activity(lv_tick_get()-60000);});wait();
        check([]{return power_screen_off()&&!power_is_asleep();},"inactive screen off without deep sleep");
        key(SDLK_F3,watch_id);check([]{return !power_screen_off()&&settings_screen_is_active();},"Back wakes screen without changing page");
        key(SDLK_F4,watch_id);
        // Use the real quick-control shortcut and the actual on-screen keypad.
        swipe(205,100,0,240);
        sample(watch_id,295,425,SDL_MOUSEBUTTONDOWN);sample(watch_id,295,425,SDL_MOUSEBUTTONUP);wait();
        check([home]{return pin_lock_active()&&home();},"Lock shortcut returns to locked clock");
        sample(watch_id,85,200,SDL_MOUSEBUTTONDOWN);sample(watch_id,85,200,SDL_MOUSEBUTTONUP);wait();
        check(pin_lock_unlock_screen_active,"touch opens PIN screen");
        swipe(205,10,0,160);check(pin_lock_unlock_screen_active,"top edge cannot bypass PIN");
        swipe(205,491,0,-160);check(pin_lock_unlock_screen_active,"bottom edge cannot bypass PIN");
        key(SDLK_F3,watch_id);check([home]{return pin_lock_active()&&home();},"Back returns to protected clock");
        key(SDLK_F3,watch_id);check(pin_lock_unlock_screen_active,"Back reopens PIN");
        key(SDLK_F2,watch_id);check([]{return power_screen_off()&&pin_lock_active();},"Power blanks locked keypad");
        sample(watch_id,85,200,SDL_MOUSEBUTTONDOWN);sample(watch_id,85,200,SDL_MOUSEBUTTONUP);wait();
        check(pin_lock_unlock_screen_active,"touch wakes directly to keypad");
        check([]{return find(lv_screen_active(),&lv_label_class,"  O  O  O  O  ")!=nullptr;},"wake contact does not enter PIN digit");
        key(SDLK_F1,watch_id);check(pin_lock_unlock_screen_active,"catalog shortcut cannot bypass PIN");
        auto pin_key=[&](int x,int y){sample(watch_id,x,y,SDL_MOUSEBUTTONDOWN);sample(watch_id,x,y,SDL_MOUSEBUTTONUP);wait();};
        pin_key(325,353);pin_key(205,353);pin_key(85,353);pin_key(325,276);
        check([]{return pin_lock_active()&&pin_lock_unlock_screen_active();},"wrong PIN stays locked");
        pin_key(205,276);pin_key(205,276);pin_key(325,276);pin_key(325,276);
        check([home]{return !pin_lock_active()&&home();},"5566 unlocks to home");
        // Real SDL mouse hold with deterministic 20 ms frames.
        sample(watch_id,90,530,SDL_MOUSEBUTTONDOWN);wait(140);
        check([]{return !power_screen_off();},"less than three seconds stays on");
        wait(15);check([]{return power_screen_locked()&&!power_screen_off()&&!power_is_asleep()&&find(lv_layer_sys(),&lv_label_class,"Entering deep sleep...");},"three seconds shows the sleep notice");
        sample(watch_id,90,530,SDL_MOUSEBUTTONUP);wait(50);
        check(power_is_asleep,"release enters deep sleep");
        key(SDLK_F3,watch_id);key(SDLK_F4,watch_id);key(SDLK_F5,watch_id);
        swipe(205,330,0,-240);tap_panel(panel.display_on);
        check(power_is_asleep,"short Back, touch and panel cannot wake power-off");
        key(SDLK_F2,watch_id);check(power_is_asleep,"short Power press cannot wake deep sleep");
        sample(watch_id,305,530,SDL_MOUSEBUTTONDOWN);wait(140);
        check(power_is_asleep,"deep sleep Back wake requires three seconds");
        wait(15);sample(watch_id,305,530,SDL_MOUSEBUTTONUP);wait(85);
        check([home]{return !power_is_asleep()&&!power_screen_locked()&&!power_screen_off()&&home();},"Back hold reboots to clock");
    }
    bool tick(){if(position==steps.size()||!ok)return false;steps[position++]();return true;}
    bool complete()const{return ok&&position==steps.size();}
};
}
