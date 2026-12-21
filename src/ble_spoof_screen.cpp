#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "ble_spoof_screen.h"
#include "bluetooth_manager.h"
#include "rid_spoof_screen.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "ble_test_profiles.h"
#include "keyboard_manager.h"
#include <LilyGoLib.h>
#include <atomic>
#include <cstdio>
namespace {
lv_obj_t *screen=nullptr,*status=nullptr,*run=nullptr,*config=nullptr,*slot_field=nullptr,*suffix_field=nullptr,*duration_field=nullptr,*interval_field=nullptr,*keyboard=nullptr,*config_hint=nullptr;
unsigned selected=0;
BleTestProfile active_profile{};
constexpr uint8_t durations[]={5,10,30};
constexpr uint16_t intervals[]={500,1000,2000};
bool owned=false,stopping=false;
uint32_t started=0;
std::atomic<int> phase{0}; // 0 idle, 1 configuring, 2 configured, 3 starting, 4 active, -1 failed
// A deliberately recognizable non-connectable lab beacon. No third-party
// manufacturer identifier, identity cloning, or flood mode.
uint8_t payload[31]{};
void idle_status(){
    if(!status)return;
    BleTestProfile p{};ble_test_profile_get(selected,p);char name[21];ble_test_profile_name(p,name,sizeof(name));
    lv_label_set_text_fmt(status,"%s | %u s | %u ms",name,unsigned(p.duration_s),unsigned(p.interval_ms));
}
void load_slot(){
    BleTestProfile p{};ble_test_profile_get(lv_dropdown_get_selected(slot_field),p);
    lv_textarea_set_text(suffix_field,p.suffix);
    for(unsigned i=0;i<3;++i){if(durations[i]==p.duration_s)lv_dropdown_set_selected(duration_field,i);if(intervals[i]==p.interval_ms)lv_dropdown_set_selected(interval_field,i);}
    lv_label_set_text(config_hint,"Name always begins with TW-TEST");
}
void close_config(){watch_keyboard_hide(keyboard);lv_obj_add_flag(config,LV_OBJ_FLAG_HIDDEN);}
#ifndef TWATCH_SIMULATOR
void gap(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t* p){
    if(event==ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT&&phase.load()==1)
        phase.store(p->adv_data_raw_cmpl.status==ESP_BT_STATUS_SUCCESS?2:-1);
    if(event==ESP_GAP_BLE_ADV_START_COMPLETE_EVT&&phase.load()==3)
        phase.store(p->adv_start_cmpl.status==ESP_BT_STATUS_SUCCESS?4:-1);
}
#endif
void stop(){
    if(!ble_legacy_advertising_available())return;
    if(!owned)return;
    phase.store(0);esp_ble_gap_stop_advertising();ble_advertiser_release();stopping=ble_advertiser_active();owned=stopping;
}
void start(lv_event_t*){
    if(owned){stop();lv_label_set_text(status,"Test stopped");lv_label_set_text(lv_obj_get_child(run,0),"START TEST");return;}
    if(!tool_policy_enabled("tool:ble-spoof/tests"))return;
    if(!ble_legacy_advertising_available()){lv_label_set_text(status,"NimBLE migration pending");return;}
    ble_test_profile_get(selected,active_profile);
    size_t bytes=ble_test_profile_payload(active_profile,payload,sizeof(payload));if(!bytes)return;
    if(!ble_advertiser_acquire()){lv_label_set_text(status,"NimBLE migration pending");return;}
    owned=true;stopping=false;started=millis();phase.store(1);
#ifndef TWATCH_SIMULATOR
    ble_gap_forward_set(gap);
#endif
    if(esp_ble_gap_config_adv_data_raw(payload,bytes)!=0)phase.store(-1);
#ifdef TWATCH_SIMULATOR
    else phase.store(2);
#endif
    lv_label_set_text(status,"Preparing test beacon...");
}
void tick(lv_timer_t*){
    if(!ble_legacy_advertising_available())return;
    if(!owned)return;
    if(stopping){ble_advertiser_release();owned=ble_advertiser_active();stopping=owned;return;}
    if(lv_screen_active()!=screen||millis()-started>=uint32_t(active_profile.duration_s)*1000){stop();if(status)lv_label_set_text(status,"Test stopped");if(run)lv_label_set_text(lv_obj_get_child(run,0),"START TEST");return;}
    int p=phase.load();
    if(p==2){
        esp_ble_adv_params_t a={};a.adv_int_min=a.adv_int_max=uint16_t(active_profile.interval_ms*8/5);
        a.adv_type=ADV_TYPE_NONCONN_IND;
#ifdef TWATCH_SIMULATOR
        a.own_addr_type=0;
#else
        a.own_addr_type=BLE_ADDR_TYPE_PUBLIC;
#endif
        a.channel_map=ADV_CHNL_ALL;a.adv_filter_policy=ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
        phase.store(3);
        if(esp_ble_gap_start_advertising(&a)!=0)phase.store(-1);
#ifdef TWATCH_SIMULATOR
        else phase.store(4);
#endif
    }else if(p==4){
        char name[21];ble_test_profile_name(active_profile,name,sizeof(name));
        lv_label_set_text_fmt(status,"%s | %lu s left",name,(unsigned long)(active_profile.duration_s-(millis()-started)/1000));
        lv_label_set_text(lv_obj_get_child(run,0),"STOP TEST");
    }else if(p<0||(p!=4&&millis()-started>4000)){
        stop();lv_label_set_text(status,"Beacon start failed");lv_label_set_text(lv_obj_get_child(run,0),"START TEST");
    }
}
lv_obj_t* btn(const char* s,int y,lv_event_cb_t cb,lv_obj_t* parent=nullptr){
    auto* b=lv_btn_create(parent?parent:screen);lv_obj_set_size(b,300,62);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x16473f),0);auto* l=lv_label_create(b);lv_label_set_text(l,s);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
}
void ble_spoof_screen_create(){
    screen=owned_screen_create("tool:ble-spoof/tests","ble spoof");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"BLE Spoof");lv_obj_set_style_text_font(title,&lv_font_montserrat_40,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,8);
    auto* hint=lv_label_create(screen);lv_label_set_text(hint,"Controlled RF lab only\nNon-connectable test beacon");lv_obj_set_style_text_align(hint,LV_TEXT_ALIGN_CENTER,0);lv_obj_align(hint,LV_ALIGN_TOP_MID,0,66);
    run=btn("START TEST",124,start);
    status=lv_label_create(screen);lv_obj_set_width(status,355);lv_obj_set_style_text_align(status,LV_TEXT_ALIGN_CENTER,0);lv_label_set_text(status,"TW-TEST | 30 s auto stop");lv_obj_align(status,LV_ALIGN_TOP_MID,0,201);
    btn("TEST PROFILES",246,[](lv_event_t*){
        if(owned){lv_label_set_text(status,"Stop test before editing");return;}
        lv_dropdown_set_selected(slot_field,selected);load_slot();lv_obj_clear_flag(config,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(config);
    });
    btn("BACK",394,[](lv_event_t*){stop();if(!tool_folder_show("BLE Spoof"))tools_screen_show();});
    config=lv_obj_create(screen);lv_obj_set_pos(config,25,65);lv_obj_set_size(config,360,396);
    lv_obj_clear_flag(config,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_color(config,lv_color_hex(0x142523),0);lv_obj_set_style_pad_all(config,4,0);
    auto label=[&](const char* text,int y){auto* l=lv_label_create(config);lv_label_set_text(l,text);lv_obj_set_pos(l,7,y);return l;};
    label("Profile slot",8);slot_field=lv_dropdown_create(config);lv_obj_set_pos(slot_field,160,3);lv_obj_set_size(slot_field,180,40);lv_dropdown_set_options(slot_field,"Slot 1\nSlot 2\nSlot 3\nSlot 4");
    label("TW-TEST suffix (optional)",53);suffix_field=lv_textarea_create(config);lv_obj_set_pos(suffix_field,7,80);lv_obj_set_size(suffix_field,333,42);lv_textarea_set_one_line(suffix_field,true);lv_textarea_set_max_length(suffix_field,12);lv_textarea_set_accepted_chars(suffix_field,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    label("Duration",134);duration_field=lv_dropdown_create(config);lv_obj_set_pos(duration_field,160,129);lv_obj_set_size(duration_field,180,40);lv_dropdown_set_options(duration_field,"5 s\n10 s\n30 s");
    label("Interval",182);interval_field=lv_dropdown_create(config);lv_obj_set_pos(interval_field,160,177);lv_obj_set_size(interval_field,180,40);lv_dropdown_set_options(interval_field,"500 ms\n1000 ms\n2000 ms");
    config_hint=label("Name always begins with TW-TEST",233);lv_obj_set_width(config_hint,330);
    btn("SAVE & SELECT",267,[](lv_event_t*){
        BleTestProfile p{};snprintf(p.suffix,sizeof(p.suffix),"%s",lv_textarea_get_text(suffix_field));
        p.duration_s=durations[lv_dropdown_get_selected(duration_field)];p.interval_ms=intervals[lv_dropdown_get_selected(interval_field)];
        unsigned slot=lv_dropdown_get_selected(slot_field);
        if(!ble_test_profile_put(slot,p)){lv_label_set_text(config_hint,"Could not save profile");return;}
        selected=slot;close_config();idle_status();
    },config);
    auto* cancel=btn("CANCEL",336,[](lv_event_t*){close_config();},config);lv_obj_set_height(cancel,42);
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(suffix_field,[](lv_event_t*){watch_keyboard_show(keyboard,suffix_field);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_event_cb(slot_field,[](lv_event_t*){load_slot();},LV_EVENT_VALUE_CHANGED,nullptr);
    close_config();
    lv_obj_add_event_cb(screen,[](lv_event_t*){ble_spoof_screen_stop();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_timer_create(tick,200,nullptr);
}
void ble_spoof_screen_show(){if(!tool_policy_enabled("tool:ble-spoof/tests"))return;idle_status();lv_scr_load(screen);}
void ble_spoof_screen_stop(){stop();if(config)close_config();idle_status();if(run)lv_label_set_text(lv_obj_get_child(run,0),"START TEST");}
bool ble_spoof_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool ble_spoof_test_running(){return owned;}
