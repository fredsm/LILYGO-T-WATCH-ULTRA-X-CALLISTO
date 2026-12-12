#include "screen_owner.h"
#include "shortcut_registry.h"
#include "api_tools_screen.h"
#include "adsb_screen.h"
#include "calmati_remote_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "api_client.h"
#include "memory_manager.h"
#include <new>
#include <lvgl.h>
namespace {
lv_obj_t* screen=nullptr;
lv_obj_t* buttons[2];
lv_obj_t* profiles_button=nullptr,*profiles_screen=nullptr,*profiles_status=nullptr;
lv_timer_t* profiles_timer=nullptr;
lv_obj_t* empty=nullptr;
lv_obj_t* button(const char* title,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,300,68);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
void refresh_profiles(){
    if(!profiles_status)return;auto r=api_client_status();
    lv_label_set_text_fmt(profiles_status,"%s · HTTP %d",r.text,r.http);
}
void show_profiles(){
    if(profiles_screen){lv_screen_load(profiles_screen);return;}
    profiles_screen=owned_screen_create("API Tools","api tools");lv_obj_set_style_bg_color(profiles_screen,lv_color_black(),0);lv_obj_set_style_text_color(profiles_screen,lv_color_white(),0);
    lv_obj_set_flex_flow(profiles_screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(profiles_screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);lv_obj_set_style_pad_top(profiles_screen,35,0);lv_obj_set_style_pad_bottom(profiles_screen,42,0);
    auto label=[&](const char* text){auto* l=lv_label_create(profiles_screen);lv_label_set_text(l,text);lv_obj_set_width(l,320);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);return l;};
    label("API PROFILES");label("Configure via Panel");profiles_status=label("Idle");
    auto row=[&](const char* text,lv_event_cb_t cb,void* data){auto* b=lv_button_create(profiles_screen);lv_obj_set_size(b,320,50);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_set_width(l,294);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);};
    auto* p=static_cast<ApiProfile*>(tw_memory::allocate(MemoryOwner::ApiClient,sizeof(ApiProfile)));unsigned count=0;
    if(p){new(p)ApiProfile;for(unsigned i=0;i<API_PROFILE_COUNT;++i)if(api_client_load(i,*p)){++count;row(p->name,[](lv_event_t* e){auto i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!api_client_run(i))lv_label_set_text(profiles_status,"Unavailable: check radio and Vault");else refresh_profiles();},reinterpret_cast<void*>(uintptr_t(i)));}tw_memory::release(MemoryOwner::ApiClient,p,sizeof(ApiProfile));}
    if(!count)label("No profiles configured.");
    row("Stop current",[](lv_event_t*){api_client_stop();refresh_profiles();},nullptr);
    row("Back",[](lv_event_t*){api_tools_screen_show();},nullptr);
    lv_obj_add_event_cb(profiles_screen,[](lv_event_t* e){if(profiles_timer)lv_timer_delete(profiles_timer);profiles_timer=nullptr;profiles_status=nullptr;profiles_screen=nullptr;lv_obj_delete_async(static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_SCREEN_UNLOADED,nullptr);
    profiles_timer=lv_timer_create([](lv_timer_t*){refresh_profiles();},1000,nullptr);refresh_profiles();lv_screen_load(profiles_screen);
}

}
void api_tools_screen_create(){
    if(screen)return;screen=owned_screen_create("API Tools","api tools");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"API TOOLS");lv_obj_set_style_text_color(title,lv_color_white(),0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,42);
    buttons[0]=button("T-Dongle-C5 (LAN)",118,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Dongle);});
    buttons[1]=button("ADS-B Radar (Internet)",208,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Adsb);});
    profiles_button=button("API Profiles",298,[](lv_event_t*){show_profiles();});
    button("Back",388,[](lv_event_t*){tools_screen_show();});
    empty=lv_label_create(screen);lv_label_set_text(empty,"No enabled subtools");lv_obj_set_style_text_color(empty,lv_color_white(),0);lv_obj_align(empty,LV_ALIGN_TOP_MID,0,120);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)tools_screen_show();},LV_EVENT_GESTURE,nullptr);
}
void api_tools_screen_show(){if(!tool_policy_enabled("API Tools"))return;if(!screen)api_tools_screen_create();const ToolId ids[]={ToolId::Dongle,ToolId::Adsb};
    unsigned shown=0;
    for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);++i){
        if(tool_policy_enabled(tool_catalog_entry(static_cast<unsigned>(ids[i]))->reference)){
            lv_obj_clear_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);
            lv_obj_align(buttons[i],LV_ALIGN_TOP_MID,0,118+90*shown);++shown;
        }else lv_obj_add_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_align(profiles_button,LV_ALIGN_TOP_MID,0,118+90*shown);lv_obj_add_flag(empty,LV_OBJ_FLAG_HIDDEN);
    lv_scr_load(screen);}
bool api_tools_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool api_tools_screen_back(){if(profiles_screen&&lv_screen_active()==profiles_screen){api_tools_screen_show();return true;}if(api_tools_screen_is_active()){tools_screen_show();return true;}if(adsb_screen_is_active()||calmati_remote_screen_is_active()){adsb_screen_stop();if(tool_launch_direct_child("API Tools"))tool_launch_return_to_origin();else api_tools_screen_show();return true;}return false;}
