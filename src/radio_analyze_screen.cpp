#include "screen_owner.h"
#include "radio_analyze_screen.h"
#include "radio_selection_ui.h"
#include "scan_radio.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "analyze_screen.h"
#include "bt_analyze_screen.h"
#include "waterfall_screen.h"
#include <lvgl.h>
#include <Arduino.h>

namespace {
lv_obj_t *screen=nullptr,*start_label=nullptr,*status=nullptr,*settings=nullptr,*bars[4]{},*counts[4]{},*detail[3]{};
RadioSelectionUi selection;
RadioObservation last{};
uint32_t sampled=0;
bool own=false,failed=false;
constexpr auto client=ScanRadioClient::Analyze;
lv_obj_t* button(const char* title,lv_event_cb_t cb){
    auto* b=lv_button_create(screen);lv_obj_set_width(b,lv_pct(100));lv_obj_set_height(b,42);
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
void refresh(lv_timer_t*){
    if(!radio_analyze_screen_is_active())return;
    if(own&&!scan_radio_owned(client))own=false;
    lv_label_set_text(start_label,own?"STOP":"START");
    for(auto* b:detail){if(own)lv_obj_add_state(b,LV_STATE_DISABLED);else lv_obj_clear_state(b,LV_STATE_DISABLED);}
    if(own)lv_obj_add_state(settings,LV_STATE_DISABLED);else lv_obj_clear_state(settings,LV_STATE_DISABLED);
    if(!own){lv_label_set_text(status,failed?"Radio busy or no selection":"Idle — select radios");return;}
    const auto now=millis();
    if(now-sampled<1000)return;
    auto r=scan_radio_observation();
    uint32_t totals[]={r.wifi,r.ble,r.lora,r.fsk}, prev[]={last.wifi,last.ble,last.lora,last.fsk};
    for(int i=0;i<4;++i){
        unsigned delta=totals[i]-prev[i];lv_bar_set_value(bars[i],delta>100?100:delta,LV_ANIM_OFF);
        lv_label_set_text_fmt(counts[i],"%lu (+%u)",(unsigned long)totals[i],delta);
    }
    lv_label_set_text_fmt(status,"%s | LoRa %.0f dBm / %.1f dB | FSK %.0f dBm",
                          scan_radio_phase_name(),r.lora_rssi,r.lora_snr,r.fsk_rssi);
    last=r;sampled=now;
}
}
void radio_analyze_screen_create(){
    if(screen)return;
    screen=owned_screen_create("Analyze","radio analyze");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,28,0);lv_obj_set_style_pad_row(screen,5,0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"Analyze — radio activity");
    settings=button("Select radios",[](lv_event_t*){selection.show();});
    auto* start=button("START",[](lv_event_t*){
        if(own){radio_analyze_screen_stop();}
        else{own=scan_radio_start(selection.value(),nullptr,nullptr,client);failed=!own;last={};sampled=millis();}
        refresh(nullptr);
    });start_label=lv_obj_get_child(start,0);
    status=lv_label_create(screen);lv_obj_set_width(status,lv_pct(100));lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);
    const char* names[]={"WiFi beacons","BLE adverts","LoRa packets","FSK packets"};
    for(int i=0;i<4;++i){
        auto* row=lv_obj_create(screen);lv_obj_set_size(row,lv_pct(100),28);
        lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(row,0,0);lv_obj_set_style_pad_all(row,0,0);
        auto* name=lv_label_create(row);lv_label_set_text(name,names[i]);lv_obj_align(name,LV_ALIGN_LEFT_MID,0,0);
        bars[i]=lv_bar_create(row);lv_obj_set_size(bars[i],75,12);lv_obj_align(bars[i],LV_ALIGN_CENTER,12,0);lv_bar_set_range(bars[i],0,100);
        counts[i]=lv_label_create(row);lv_label_set_text(counts[i],"0");lv_obj_align(counts[i],LV_ALIGN_RIGHT_MID,0,0);
    }
    detail[0]=button("Start WiFi Channel Activity",[](lv_event_t*){analyze_screen_show();});
    detail[1]=button("Start BLE Activity",[](lv_event_t*){bt_analyze_screen_show();});
    detail[2]=button("Start Packet Activity Waterfall",[](lv_event_t*){waterfall_screen_show();});
    lv_obj_add_event_cb(screen,[](lv_event_t*){radio_analyze_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP)radio_analyze_screen_back();},LV_EVENT_GESTURE,nullptr);
    selection.create(screen);lv_timer_create(refresh,250,nullptr);
}
void radio_analyze_screen_show(){if(!tool_policy_enabled("Analyze"))return;radio_analyze_screen_create();lv_scr_load(screen);refresh(nullptr);}
void radio_analyze_screen_stop(){if(scan_radio_owned(client))scan_radio_stop();own=false;failed=false;selection.hide();}
bool radio_analyze_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool radio_analyze_screen_back(){
    if(radio_analyze_screen_is_active()){radio_analyze_screen_stop();tools_screen_show();return true;}
    if(analyze_screen_is_active()||bt_analyze_screen_is_active()||waterfall_screen_is_active()){
        analyze_screen_stop();bt_analyze_screen_stop();waterfall_screen_stop();radio_analyze_screen_show();return true;
    }
    return false;
}
