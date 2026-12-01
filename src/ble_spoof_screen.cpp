#include "ble_spoof_screen.h"
#include "ble_scan_manager.h"
#include "rid_spoof_screen.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include <LilyGoLib.h>
#include <atomic>
namespace {
lv_obj_t *screen=nullptr,*status=nullptr,*run=nullptr;
bool owned=false,stopping=false;
uint32_t started=0;
std::atomic<int> phase{0}; // 0 idle, 1 configuring, 2 configured, 3 starting, 4 active, -1 failed
// A deliberately recognizable non-connectable lab beacon. No third-party
// manufacturer identifier, identity cloning, or flood mode.
uint8_t payload[]={2,1,6,8,9,'T','W','-','T','E','S','T'};
#ifndef TWATCH_SIMULATOR
void gap(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t* p){
    if(event==ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT&&phase.load()==1)
        phase.store(p->adv_data_raw_cmpl.status==ESP_BT_STATUS_SUCCESS?2:-1);
    if(event==ESP_GAP_BLE_ADV_START_COMPLETE_EVT&&phase.load()==3)
        phase.store(p->adv_start_cmpl.status==ESP_BT_STATUS_SUCCESS?4:-1);
}
#endif
void stop(){
    if(!owned)return;
    phase.store(0);esp_ble_gap_stop_advertising();ble_advertiser_release();stopping=ble_advertiser_active();owned=stopping;
}
void start(lv_event_t*){
    if(owned){stop();lv_label_set_text(status,"Test stopped");lv_label_set_text(lv_obj_get_child(run,0),"START TEST");return;}
    if(!tool_policy_enabled("BLE Spoof"))return;
    if(!ble_advertiser_acquire()){lv_label_set_text(status,"BLE busy: stop other BLE tools");return;}
    owned=true;stopping=false;started=millis();phase.store(1);
#ifndef TWATCH_SIMULATOR
    ble_gap_forward_set(gap);
#endif
    if(esp_ble_gap_config_adv_data_raw(payload,sizeof(payload))!=0)phase.store(-1);
#ifdef TWATCH_SIMULATOR
    else phase.store(2);
#endif
    lv_label_set_text(status,"Preparing test beacon...");
}
void tick(lv_timer_t*){
    if(!owned)return;
    if(stopping){ble_advertiser_release();owned=ble_advertiser_active();stopping=owned;return;}
    if(lv_screen_active()!=screen||millis()-started>=30000){stop();if(status)lv_label_set_text(status,"Test stopped");if(run)lv_label_set_text(lv_obj_get_child(run,0),"START TEST");return;}
    int p=phase.load();
    if(p==2){
        esp_ble_adv_params_t a={};a.adv_int_min=0x320;a.adv_int_max=0x320;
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
        lv_label_set_text_fmt(status,"TW-TEST | %lu s left",(unsigned long)(30-(millis()-started)/1000));
        lv_label_set_text(lv_obj_get_child(run,0),"STOP TEST");
    }else if(p<0||(p!=4&&millis()-started>4000)){
        stop();lv_label_set_text(status,"Beacon start failed");lv_label_set_text(lv_obj_get_child(run,0),"START TEST");
    }
}
lv_obj_t* btn(const char* s,int y,lv_event_cb_t cb){
    auto* b=lv_btn_create(screen);lv_obj_set_size(b,300,62);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x16473f),0);auto* l=lv_label_create(b);lv_label_set_text(l,s);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
}
void ble_spoof_screen_create(){
    screen=lv_obj_create(nullptr);lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"BLE Spoof");lv_obj_set_style_text_font(title,&lv_font_montserrat_40,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,8);
    auto* hint=lv_label_create(screen);lv_label_set_text(hint,"Controlled RF lab only\nNon-connectable test beacon");lv_obj_set_style_text_align(hint,LV_TEXT_ALIGN_CENTER,0);lv_obj_align(hint,LV_ALIGN_TOP_MID,0,66);
    run=btn("START TEST",124,start);
    status=lv_label_create(screen);lv_label_set_text(status,"TW-TEST | 30 s auto stop");lv_obj_align(status,LV_ALIGN_TOP_MID,0,201);
    btn("RID Spoof (existing test)",250,[](lv_event_t*){stop();if(!owned)rid_spoof_screen_show();});
    btn("BACK",344,[](lv_event_t*){stop();tools_screen_show();});
    lv_obj_add_event_cb(screen,[](lv_event_t*){ble_spoof_screen_stop();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_timer_create(tick,200,nullptr);
}
void ble_spoof_screen_show(){if(!tool_policy_enabled("BLE Spoof"))return;lv_scr_load(screen);}
void ble_spoof_screen_stop(){stop();if(status)lv_label_set_text(status,"TW-TEST | 30 s auto stop");if(run)lv_label_set_text(lv_obj_get_child(run,0),"START TEST");}
bool ble_spoof_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool ble_spoof_test_running(){return owned;}
