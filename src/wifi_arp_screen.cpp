#include "screen_owner.h"
#include "shortcut_registry.h"
#include "wifi_arp_screen.h"
#include "wifi_audit_screen.h"
#include "wifi_screen.h"
#include "wifi_radio_screen.h"
#include "camera_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "wifi_manager.h"
#include <lvgl.h>
#include "pingsweep.h"
#include <WiFi.h>
#include <cstdio>
namespace {
lv_obj_t* arp=nullptr;
lv_obj_t* arp_list=nullptr;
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
void wifi_arp_screen_create(){
    if(arp)return;
    arp=owned_screen_create("tool:wifi-audit/arp-audit","wifi arp");lv_obj_set_style_bg_color(arp,lv_color_black(),0);
    lv_obj_set_style_pad_all(arp,24,0);lv_obj_set_flex_flow(arp,LV_FLEX_FLOW_COLUMN);
    auto* info=lv_label_create(arp);lv_obj_set_width(info,lv_pct(100));lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);
    lv_label_set_text(info,"ARP Audit\nCached LAN sweep mappings; may be stale. Not proof of spoofing.");
    lv_obj_set_style_text_color(info,lv_color_white(),0);
    arp_list=lv_obj_create(arp);lv_obj_set_width(arp_list,lv_pct(100));lv_obj_set_flex_grow(arp_list,1);
    lv_obj_set_flex_flow(arp_list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_bg_color(arp_list,lv_color_black(),0);
    lv_obj_add_event_cb(arp,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)wifi_audit_return();},LV_EVENT_GESTURE,nullptr);

}
void wifi_arp_screen_show(){if(tool_policy_enabled("tool:wifi-audit/arp-audit")){wifi_arp_screen_create();arp_snapshot();}}
bool wifi_arp_screen_is_active(){return arp&&lv_screen_active()==arp;}
bool wifi_arp_screen_back(){if(!wifi_arp_screen_is_active())return false;wifi_audit_return();return true;}
