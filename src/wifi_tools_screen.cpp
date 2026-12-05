#include "shortcut_registry.h"
#include "wifi_tools_screen.h"
#include "wifi_screen.h"
#include "wifi_radio_screen.h"
#include "camera_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "wifi_discovery_manager.h"
#include <lvgl.h>
#include "pingsweep.h"
#include <WiFi.h>
#include <cstdio>
namespace {
lv_obj_t* screen=nullptr;
lv_obj_t* arp=nullptr;
lv_obj_t* arp_list=nullptr;
bool diagnostics=false;
lv_obj_t* buttons[4];
lv_obj_t* empty=nullptr;
lv_obj_t* button(const char* text,int y,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,350,66);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
void arp_snapshot(){
    lv_obj_clean(arp_list);
    auto ip=WiFi.gatewayIP();
    uint32_t gateway=(uint32_t(ip[0])<<24)|(uint32_t(ip[1])<<16)|(uint32_t(ip[2])<<8)|uint32_t(ip[3]);
    const bool connected=WiFi.status()==WL_CONNECTED;
    for(int i=0;i<pingsweep_device_count();++i){
        const auto* d=pingsweep_device(i);if(!d||!d->has_mac)continue;
        auto* l=lv_label_create(arp_list);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(l,"%lu.%lu.%lu.%lu%s\n%02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned long)(d->ip>>24),(unsigned long)((d->ip>>16)&255),(unsigned long)((d->ip>>8)&255),(unsigned long)(d->ip&255),
             connected&&d->ip==gateway?" (gateway IP)":"",d->mac[0],d->mac[1],d->mac[2],d->mac[3],d->mac[4],d->mac[5]);
        lv_obj_set_style_text_color(l,lv_color_white(),0);
    }
    if(!lv_obj_get_child_count(arp_list)){
        auto* l=lv_label_create(arp_list);lv_label_set_text(l,"No cached MAC mappings.\nRun LAN discovery first.");lv_obj_set_style_text_color(l,lv_color_white(),0);
    }
    lv_scr_load(arp);
}

}
void wifi_tools_screen_create(){
    if(screen)return;
    screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"WiFi");lv_obj_align(title,LV_ALIGN_TOP_MID,0,30);
    lv_obj_set_style_text_color(title,lv_color_white(),0);
    buttons[0]=button("Networks / LAN",70,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Networks);});
    buttons[1]=button("Network Diagnostics",155,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Diagnostics);});
    buttons[2]=button("Camera Service Discovery",240,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::Cameras);});
    buttons[3]=button("ARP Audit",325,[](lv_event_t*){tool_catalog_open_from_folder(ToolId::ArpAudit);});
    empty=lv_label_create(screen);lv_label_set_text(empty,"No enabled subtools");lv_obj_set_style_text_color(empty,lv_color_white(),0);lv_obj_align(empty,LV_ALIGN_TOP_MID,0,120);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)wifi_tools_screen_back();},LV_EVENT_GESTURE,nullptr);
    arp=lv_obj_create(nullptr);lv_obj_set_style_bg_color(arp,lv_color_black(),0);
    lv_obj_set_style_pad_all(arp,24,0);lv_obj_set_flex_flow(arp,LV_FLEX_FLOW_COLUMN);
    auto* info=lv_label_create(arp);lv_obj_set_width(info,lv_pct(100));lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);
    lv_label_set_text(info,"ARP Audit\nCached LAN sweep mappings; may be stale. Not proof of spoofing.");
    lv_obj_set_style_text_color(info,lv_color_white(),0);
    arp_list=lv_obj_create(arp);lv_obj_set_width(arp_list,lv_pct(100));lv_obj_set_flex_grow(arp_list,1);
    lv_obj_set_flex_flow(arp_list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_bg_color(arp_list,lv_color_black(),0);
    lv_obj_add_event_cb(arp,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)wifi_tools_screen_show();},LV_EVENT_GESTURE,nullptr);

}
void wifi_tools_screen_show(){
    if(!tool_policy_enabled("WiFi"))return;
    wifi_tools_screen_create();diagnostics=false;const ToolId ids[]={ToolId::Networks,ToolId::Diagnostics,ToolId::Cameras,ToolId::ArpAudit};
    unsigned shown=0;
    for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);++i){
        if(tool_policy_enabled(tool_catalog_entry(static_cast<unsigned>(ids[i]))->reference)){
            lv_obj_clear_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);
            lv_obj_align(buttons[i],LV_ALIGN_TOP_MID,0,70+85*shown);++shown;
        }else lv_obj_add_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);
    }
    if(shown)lv_obj_add_flag(empty,LV_OBJ_FLAG_HIDDEN);else lv_obj_clear_flag(empty,LV_OBJ_FLAG_HIDDEN);
    lv_scr_load(screen);
}
bool wifi_tools_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool wifi_tools_screen_back(){
    if(wifi_tools_screen_is_active()){tools_screen_show();return true;}
    if(arp&&lv_screen_active()==arp){wifi_tools_screen_show();return true;}
    if(wifi_screen_is_active()||camera_screen_is_active()||(diagnostics&&wifi_radio_screen_is_active())){
        wifi_discovery_stop();camera_screen_stop();wifi_tools_screen_show();return true;
    }
    return false;
}

void wifi_tools_show_diagnostics(){if(tool_policy_enabled("tool:wifi/diagnostics")){wifi_tools_screen_create();diagnostics=true;wifi_radio_screen_show();}}
void wifi_tools_show_arp(){if(tool_policy_enabled("tool:wifi/arp-audit")){wifi_tools_screen_create();arp_snapshot();}}
