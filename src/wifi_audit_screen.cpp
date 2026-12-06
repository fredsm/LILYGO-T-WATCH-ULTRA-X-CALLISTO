#include "wifi_audit_screen.h"
#include "wifi_audit.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "network_access.h"
#include <ctime>
#include "shortcut_registry.h"
#include "handshake.h"
#include <cstdio>
#include <cstring>
#include <WiFi.h>
#include <lvgl.h>

namespace {
lv_obj_t *home=nullptr,*detail=nullptr,*status=nullptr,*list=nullptr,*scan_label=nullptr,*group_screen=nullptr,*group_summary=nullptr,*activity_screen=nullptr,*activity_status=nullptr,*activity_list=nullptr;
size_t activity_page=0;
constexpr size_t activity_page_size=8;
lv_obj_t* group_checks[WIFI_SIGNATURE_GROUP_COUNT]{};
enum class Page {AccessPoints, Signatures, Security};
Page page=Page::AccessPoints;
bool waiting=false;
lv_obj_t* child_buttons[TOOL_CHILD_COUNT]={};
lv_obj_t* button(lv_obj_t* parent,const char* title,lv_event_cb_t callback){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,lv_pct(100),48);
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);
    lv_obj_add_event_cb(b,callback,LV_EVENT_CLICKED,nullptr);return l;
}
lv_obj_t* root(){
    auto* s=lv_obj_create(nullptr);lv_obj_set_style_bg_color(s,lv_color_black(),0);
    lv_obj_set_style_pad_all(s,28,0);lv_obj_set_style_pad_row(s,8,0);
    lv_obj_set_flex_flow(s,LV_FLEX_FLOW_COLUMN);
    return s;
}
void label(lv_obj_t* parent,const char* text){
    auto* l=lv_label_create(parent);lv_obj_set_width(l,lv_pct(100));
    lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,text);lv_obj_set_style_text_color(l,lv_color_white(),0);
}
void results(){
    lv_obj_clean(list);
    unsigned shown=0;
    for(size_t i=0;i<wifi_discovery_count();++i){
        const auto* n=wifi_discovery_network(i);if(!n)continue;
        const char* signature=wifi_audit_signature(*n);
        bool conflict=false;
        for(size_t j=0;j<wifi_discovery_count();++j){
            const auto* other=wifi_discovery_network(j);
            if(other&&wifi_audit_security_conflict(*n,*other)){conflict=true;break;}
        }
        if(signature&&!wifi_audit_signature_selected(signature))signature=nullptr;
        if(page==Page::Signatures&&!signature)continue;
        if(page==Page::Security&&!conflict)continue;
        char row[150];
        snprintf(row,sizeof(row),"%s | ch %u | %ld dBm\n%s%s%s",
            n->ssid[0]?n->ssid:"(hidden)",unsigned(n->channel),long(n->rssi),
            n->open?"Open":n->auth==WIFI_AUTH_WPA3_PSK?"WPA3":n->auth==WIFI_AUTH_WPA2_WPA3_PSK?"WPA2/WPA3":"Secured",signature?" | possible match: ":"",signature?signature:"");
        label(list,row);
        if(conflict)label(list,"Different security modes for this SSID");
        ++shown;
    }
    if(!shown)label(list,"No matching observations in this scan");
}
void open(Page p){
    page=p;waiting=false;lv_obj_clean(list);
    lv_label_set_text(status,p==Page::AccessPoints?"Nearby 2.4 GHz access points":p==Page::Signatures?"Existing vendor/name signatures; possible matches only":"Same SSID, different security mode; review manually");
    lv_label_set_text(scan_label,"SCAN");
    label(list,"Tap SCAN for a passive snapshot");
    lv_scr_load(detail);
}
void refresh(lv_timer_t*){
    if(!waiting)return;
    const auto state=wifi_discovery_state();
    if(state==WifiDiscoveryState::Running)return;
    waiting=false;lv_label_set_text(scan_label,"SCAN");
    if(state==WifiDiscoveryState::Complete){lv_label_set_text(status,"Scan complete — local results only");results();}
    else lv_label_set_text(status,state==WifiDiscoveryState::Cancelled?"Scan cancelled":"Scan failed / busy");
}
void sync_groups(){
    const auto mask=wifi_audit_groups();
    for(unsigned i=0;i<WIFI_SIGNATURE_GROUP_COUNT;++i){
        if(mask&(1u<<i))lv_obj_add_state(group_checks[i],LV_STATE_CHECKED);
        else lv_obj_clear_state(group_checks[i],LV_STATE_CHECKED);
    }
}
void save_groups(uint32_t mask){
    lv_label_set_text(group_summary,wifi_audit_set_groups(mask)?"Saved selections":"Could not save selection");
    sync_groups();
}
void activity_refresh(){
    size_t n=network_activity_count();if(activity_page*activity_page_size>=n)activity_page=0;
    char title[100];snprintf(title,sizeof(title),"Internet %s | %u records | Page %u/%u",network_access_enabled()?"ON":"OFF",unsigned(n),unsigned(activity_page+1),unsigned(n?(n+activity_page_size-1)/activity_page_size:1));
    lv_label_set_text(activity_status,title);lv_obj_clean(activity_list);
    if(!network_access_log_available()){label(activity_list,"Log unavailable (PSRAM allocation failed). Policy remains active.");return;}
    if(!n){label(activity_list,"No activity recorded yet.");return;}
    for(size_t i=activity_page*activity_page_size;i<n&&i<(activity_page+1)*activity_page_size;++i){
        NetworkActivity e{};if(!network_activity_read(i,e))break;
        char stamp[32];if(e.epoch){time_t when=e.epoch;struct tm t{};gmtime_r(&when,&t);strftime(stamp,sizeof(stamp),"%H:%M:%S UTC",&t);}else snprintf(stamp,sizeof(stamp),"+%lus",(unsigned long)(e.uptime_ms/1000));
        char row[260];snprintf(row,sizeof(row),"%s | %s %s x%lu\n%s | %s\n%s",stamp,e.allowed?"ALLOWED":"BLOCKED",e.local?"LAN":"Non-local",(unsigned long)e.count,e.tool,e.protocol,e.destination);
        label(activity_list,row);auto* l=lv_obj_get_child(activity_list,-1);lv_obj_set_style_text_font(l,&lv_font_montserrat_14,0);lv_obj_set_style_text_color(l,e.allowed?lv_color_hex(0xb7e4cf):lv_color_hex(0xff8888),0);
    }
    lv_obj_scroll_to_y(activity_list,0,LV_ANIM_OFF);
}
void exit_gesture(lv_event_t* e){
    auto* in=lv_event_get_indev(e);if(in&&lv_indev_get_gesture_dir(in)==LV_DIR_TOP)wifi_audit_screen_back();
}
}
void wifi_audit_screen_create(){
    if(home)return;
    home=root();label(home,"WiFi Audit");
    button(home,"Access Points",[](lv_event_t*){wifi_audit_show_access_points();});
    button(home,"Signature Matches",[](lv_event_t*){wifi_audit_show_signatures();});
    button(home,"Signature Library",[](lv_event_t*){wifi_audit_show_library();});
    button(home,"Rogue AP Review",[](lv_event_t*){wifi_audit_show_security();});
    for(unsigned i=TOOL_ROOT_COUNT;i<TOOL_CATALOG_COUNT;++i){
        const auto* entry=tool_catalog_entry(i);if(strcmp(entry->parent,"WiFi Audit"))continue;
        auto* text=button(home,entry->label,[](lv_event_t* ev){
            auto* btn=static_cast<lv_obj_t*>(lv_event_get_target(ev));
            unsigned id=unsigned(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
            tool_catalog_open_from_folder(static_cast<ToolId>(id));
            if(id==unsigned(ToolId::Pwn))lv_label_set_text(lv_obj_get_child(btn,0),handshake_is_running()?"Pwn (running)":"Pwn");
        });
        auto* btn=lv_obj_get_parent(text);lv_obj_set_user_data(btn,reinterpret_cast<void*>(uintptr_t(i)));child_buttons[i-TOOL_ROOT_COUNT]=btn;
    }
    lv_obj_add_event_cb(home,exit_gesture,LV_EVENT_GESTURE,nullptr);
    group_screen=root();label(group_screen,"Signature Library");
    group_summary=lv_label_create(group_screen);lv_label_set_text(group_summary,"Choose existing signature groups");
    lv_obj_set_style_text_color(group_summary,lv_color_white(),0);
    button(group_screen,"Select All",[](lv_event_t*){save_groups(WIFI_SIGNATURE_GROUP_ALL);});
    button(group_screen,"Select None",[](lv_event_t*){save_groups(0);});
    for(unsigned i=0;i<WIFI_SIGNATURE_GROUP_COUNT;++i){
        auto* c=group_checks[i]=lv_checkbox_create(group_screen);
        lv_checkbox_set_text(c,wifi_audit_group_name(i));
        lv_obj_set_style_text_color(c,lv_color_white(),0);
        lv_obj_add_event_cb(c,[](lv_event_t* e){
            unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            uint32_t mask=wifi_audit_groups();
            if(lv_obj_has_state(group_checks[i],LV_STATE_CHECKED))mask|=1u<<i;else mask&=~(1u<<i);
            save_groups(mask);
        },LV_EVENT_VALUE_CHANGED,reinterpret_cast<void*>(uintptr_t(i)));
    }
    lv_obj_add_event_cb(group_screen,exit_gesture,LV_EVENT_GESTURE,nullptr);
    detail=root();
    status=lv_label_create(detail);lv_obj_set_width(status,lv_pct(100));
    lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(status,lv_color_white(),0);
    scan_label=button(detail,"SCAN",[](lv_event_t*){
        if(!tool_policy_enabled("WiFi Audit"))return;
        if(waiting){wifi_discovery_stop();return;}
        if(!wifi_discovery_start()){lv_label_set_text(status,"Radio unavailable / busy");return;}
        waiting=true;lv_obj_clean(list);lv_label_set_text(status,"Listening...");lv_label_set_text(scan_label,"STOP SCAN");
    });
    list=lv_obj_create(detail);lv_obj_set_width(list,lv_pct(100));lv_obj_set_flex_grow(list,1);
    lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_bg_color(list,lv_color_black(),0);
    lv_obj_add_event_cb(detail,exit_gesture,LV_EVENT_GESTURE,nullptr);
    lv_obj_add_event_cb(detail,[](lv_event_t*){wifi_audit_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_timer_create(refresh,250,nullptr);
}
void wifi_audit_screen_show(){
    if(!tool_policy_enabled("WiFi Audit"))return;
    wifi_audit_screen_create();
    for(unsigned i=TOOL_ROOT_COUNT;i<TOOL_CATALOG_COUNT;++i){
        auto* btn=child_buttons[i-TOOL_ROOT_COUNT];if(!btn)continue;
        if(tool_policy_enabled(tool_catalog_entry(i)->reference))lv_obj_clear_flag(btn,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(btn,LV_OBJ_FLAG_HIDDEN);
        if(i==unsigned(ToolId::Pwn))lv_label_set_text(lv_obj_get_child(btn,0),handshake_is_running()?"Pwn (running)":"Pwn");
    }
    lv_scr_load(home);
}
void wifi_audit_return(){if(tool_policy_enabled("WiFi Audit"))wifi_audit_screen_show();else tools_screen_show();}
void wifi_audit_screen_stop(){if(waiting){wifi_discovery_stop();waiting=false;}}
bool wifi_audit_screen_is_active(){return home&&(lv_screen_active()==home||lv_screen_active()==detail||lv_screen_active()==group_screen||lv_screen_active()==activity_screen);}
bool wifi_audit_screen_back(){
    if(!home)return false;
    if(lv_screen_active()==home){tools_screen_show();return true;}
    if(lv_screen_active()==activity_screen){wifi_audit_return();return true;}
    if(lv_screen_active()==group_screen){wifi_audit_screen_show();return true;}
    if(lv_screen_active()==detail){wifi_audit_screen_stop();wifi_audit_screen_show();return true;}
    return false;
}

void wifi_audit_show_access_points(){if(tool_policy_enabled("WiFi Audit")){wifi_audit_screen_create();open(Page::AccessPoints);}}
void wifi_audit_show_signatures(){if(tool_policy_enabled("WiFi Audit")){wifi_audit_screen_create();open(Page::Signatures);}}
void wifi_audit_show_library(){if(tool_policy_enabled("WiFi Audit")){wifi_audit_screen_create();sync_groups();lv_scr_load(group_screen);}}
void wifi_audit_show_security(){if(tool_policy_enabled("WiFi Audit")){wifi_audit_screen_create();open(Page::Security);}}

void network_activity_screen_show(){
    if(!tool_policy_enabled("tool:wifi-audit/network-activity"))return;
    wifi_audit_screen_create();
    if(!activity_screen){
        activity_screen=root();label(activity_screen,"Network Activity Log");
        activity_status=lv_label_create(activity_screen);lv_obj_set_width(activity_status,lv_pct(100));lv_label_set_long_mode(activity_status,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_font(activity_status,&lv_font_montserrat_14,0);lv_obj_set_style_text_color(activity_status,lv_color_white(),0);
        auto* actions=lv_obj_create(activity_screen);lv_obj_set_size(actions,lv_pct(100),42);lv_obj_set_style_pad_all(actions,0,0);lv_obj_set_style_bg_opa(actions,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(actions,0,0);lv_obj_set_flex_flow(actions,LV_FLEX_FLOW_ROW);
        auto action=[&](const char* text,lv_event_cb_t cb){auto* l=button(actions,text,cb);auto* b=lv_obj_get_parent(l);lv_obj_set_flex_grow(b,1);lv_obj_set_width(b,0);lv_obj_set_height(b,36);lv_obj_set_style_text_font(l,&lv_font_montserrat_14,0);};
        action("Refresh",[](lv_event_t*){activity_page=0;activity_refresh();});
        action("Prev",[](lv_event_t*){if(activity_page)--activity_page;activity_refresh();});
        action("Next",[](lv_event_t*){if((activity_page+1)*activity_page_size<network_activity_count())++activity_page;activity_refresh();});
        action("Clear",[](lv_event_t*){network_activity_clear();activity_page=0;activity_refresh();});
        activity_list=lv_obj_create(activity_screen);lv_obj_set_width(activity_list,lv_pct(100));lv_obj_set_flex_grow(activity_list,1);lv_obj_set_flex_flow(activity_list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_bg_color(activity_list,lv_color_black(),0);lv_obj_set_style_pad_row(activity_list,12,0);
        lv_obj_add_event_cb(activity_screen,exit_gesture,LV_EVENT_GESTURE,nullptr);
    }
    activity_page=0;activity_refresh();lv_scr_load(activity_screen);
}
