#include "webpanel_screen.h"
#include "webpanel.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include <lvgl.h>
#include <cstdio>
#include <initializer_list>
static lv_obj_t *screen=nullptr,*info=nullptr,*ap=nullptr,*lan=nullptr,*stop=nullptr;
static lv_timer_t* timer=nullptr;
static PanelMode chosen=PanelMode::AccessPoint;
static bool pending=false;
static void refresh(){
    if(!screen)return;
    bool running=webpanel_is_running();
    for(auto* b:{ap,lan}){if(running||pending)lv_obj_add_state(b,LV_STATE_DISABLED);else lv_obj_remove_state(b,LV_STATE_DISABLED);}
    if(running){lv_obj_remove_state(stop,LV_STATE_DISABLED);
        const char* fp=webpanel_fingerprint();
        if(webpanel_mode()==PanelMode::AccessPoint)
            lv_label_set_text_fmt(info,"AP: %s\nPassword: %s\n%s\nToken:\n%s\nSHA256 certificate:\n%.16s\n%.16s\n%.16s\n%.16s\n30 min maximum / 5 min idle",webpanel_ssid(),webpanel_password(),webpanel_address(),webpanel_token(),fp,fp+16,fp+32,fp+48);
        else lv_label_set_text_fmt(info,"LAN: %s\nToken:\n%s\nSHA256 certificate:\n%.16s\n%.16s\n%.16s\n%.16s\n30 min maximum / 5 min idle",webpanel_address(),webpanel_token(),fp,fp+16,fp+32,fp+48);
    }else{lv_obj_add_state(stop,LV_STATE_DISABLED);lv_label_set_text_fmt(info,"%s\n\nAP: direct private WiFi\nLAN: existing WiFi connection\n\nHTTPS · verify fingerprint\nPIN required to start",webpanel_status());}
}
static void verified(bool ok){pending=false;if(!tool_policy_enabled("Panel")||pin_lock_active()||power_screen_off()||power_shutting_down())return;if(ok)webpanel_start_mode(chosen);webpanel_screen_show();}
static void start(lv_event_t* e){if(webpanel_is_running()||pending)return;chosen=lv_event_get_user_data(e)?PanelMode::Lan:PanelMode::AccessPoint;pending=true;if(!pin_challenge_show("Authorize Panel",verified)){pending=false;refresh();}}
static lv_obj_t* button(lv_obj_t* parent,const char* text,lv_event_cb_t cb,void* data=nullptr){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,320,46);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);return b;}
void webpanel_screen_create(){
    if(screen)return;screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_set_style_text_color(screen,lv_color_white(),0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(screen,26,0);lv_obj_set_style_pad_bottom(screen,40,0);lv_obj_set_style_pad_row(screen,8,0);lv_obj_set_scroll_dir(screen,LV_DIR_VER);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"WEB PANEL");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_set_style_text_color(title,lv_color_hex(0x20d6b7),0);
    info=lv_label_create(screen);lv_obj_set_width(info,340);lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_font(info,&lv_font_montserrat_14,0);lv_obj_set_style_text_align(info,LV_TEXT_ALIGN_CENTER,0);
    ap=button(screen,"Start direct AP",start);lan=button(screen,"Start LAN",start,reinterpret_cast<void*>(1));stop=button(screen,"Stop Panel",[](lv_event_t*){webpanel_stop();refresh();});
    lv_obj_add_event_cb(screen,[](lv_event_t* e){auto* old=static_cast<lv_obj_t*>(lv_event_get_target(e));if(timer){lv_timer_delete(timer);timer=nullptr;}screen=info=ap=lan=stop=nullptr;lv_obj_delete_async(old);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    timer=lv_timer_create([](lv_timer_t*){refresh();},1000,nullptr);refresh();
}
void webpanel_screen_show(){if(!tool_policy_enabled("Panel"))return;webpanel_screen_create();refresh();lv_screen_load(screen);}
bool webpanel_screen_is_active(){return screen&&lv_screen_active()==screen;}
