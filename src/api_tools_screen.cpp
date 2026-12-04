#include "shortcut_registry.h"
#include "api_tools_screen.h"
#include "adsb_screen.h"
#include "calmati_remote_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include <lvgl.h>
namespace {
lv_obj_t* screen=nullptr;
void button(const char* title,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,300,68);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
}
void api_tools_screen_create(){
    if(screen)return;screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"API TOOLS");lv_obj_set_style_text_color(title,lv_color_white(),0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,42);
    button("T-Dongle-C5 (LAN)",118,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Dongle);});
    button("ADS-B Radar (Internet)",208,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Adsb);});
    button("Back",340,[](lv_event_t*){tools_screen_show();});
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)tools_screen_show();},LV_EVENT_GESTURE,nullptr);
}
void api_tools_screen_show(){if(!tool_policy_enabled("API Tools"))return;if(!screen)api_tools_screen_create();lv_scr_load(screen);}
bool api_tools_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool api_tools_screen_back(){if(api_tools_screen_is_active()){tools_screen_show();return true;}if(adsb_screen_is_active()||calmati_remote_screen_is_active()){adsb_screen_stop();api_tools_screen_show();return true;}return false;}
