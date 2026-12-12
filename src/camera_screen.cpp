#include "screen_owner.h"
#include "ui_screen_lifecycle.h"
#include "camera_screen.h"
#include "cam_audit.h"
#include "wifi_audit_screen.h"
#include "tool_policy.h"
#include <WiFi.h>
#include <lvgl.h>
namespace {
lv_obj_t *screen=nullptr,*status=nullptr,*list=nullptr,*action=nullptr;
bool started=false;
void update(lv_timer_t*){
    if(!camera_screen_is_active()||!started)return;
    CamFinding f;
    while(cam_audit_next_finding(&f)){
        auto* l=lv_label_create(list);lv_obj_set_width(l,lv_pct(100));
        lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(l,"%lu.%lu.%lu.%lu | %s\n%s",
           (unsigned long)((f.ip>>24)&255),(unsigned long)((f.ip>>16)&255),
           (unsigned long)((f.ip>>8)&255),(unsigned long)(f.ip&255),
           f.vendor?f.vendor:"Potential camera service",f.note);
        lv_obj_set_style_text_color(l,lv_color_white(),0);
    }
    if(cam_audit_is_running())lv_label_set_text_fmt(status,"Inspecting LAN: %d / %d",cam_audit_scanned(),cam_audit_total());
    else{started=false;lv_label_set_text(action,"START");lv_label_set_text(status,"Discovery finished; findings are hints only");}
}
}
void camera_screen_create(){
    if (screen) return;
    screen=owned_screen_create("tool:wifi-audit/cameras","camera");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,24,0);lv_obj_set_style_pad_row(screen,8,0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"Camera Service Discovery");lv_obj_set_style_text_color(title,lv_color_white(),0);
    status=lv_label_create(screen);lv_obj_set_width(status,lv_pct(100));lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(status,lv_color_white(),0);
    auto* b=lv_button_create(screen);lv_obj_set_size(b,lv_pct(100),52);
    action=lv_label_create(b);lv_label_set_text(action,"START");lv_obj_center(action);
    lv_obj_add_event_cb(b,[](lv_event_t*){
        if(started){camera_screen_stop();lv_label_set_text(status,"Stopped");return;}
        if(WiFi.status()!=WL_CONNECTED){lv_label_set_text(status,"Connect to your authorized LAN first");return;}
        if(!cam_audit_start()){lv_label_set_text(status,"LAN audit unavailable / busy");return;}
        lv_obj_clean(list);started=true;lv_label_set_text(action,"STOP");
    },LV_EVENT_CLICKED,nullptr);
    list=lv_obj_create(screen);lv_obj_set_width(list,lv_pct(100));lv_obj_set_flex_grow(list,1);lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(list,lv_color_black(),0);
    lv_obj_add_event_cb(screen,[](lv_event_t*){camera_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)wifi_audit_return();},LV_EVENT_GESTURE,nullptr);
    ui_screen_timer(screen, update, 500);
}
void camera_screen_show(){
    if(!tool_policy_enabled("tool:wifi-audit/cameras"))return;
    if (!screen) camera_screen_create();
    camera_screen_stop();lv_obj_clean(list);
    lv_label_set_text(status,"Inspect services on networks you administer. No credential attempts.");
    lv_scr_load(screen);
}
void camera_screen_stop(){if(started)cam_audit_stop();started=false;if(action)lv_label_set_text(action,"START");}
bool camera_screen_is_active(){return screen&&lv_screen_active()==screen;}
