#include "screen_owner.h"
#include "nfc_reader_manager.h"
#include "subghz_manager.h"
#include "ble_pair_audit.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "ble_spoof_screen.h"
#include "rid_spoof_screen.h"
#include "bluetooth_manager.h"
#include "radio_control.h"
#include "wifi_manager.h"
#include "lora_screen.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "band_scanner_screen.h"
#include "task_manager.h"
#include "map_tile_loader.h"
#include "map_search_builder.h"
#include "map_search_screen.h"
#include "storage_manager.h"
#include "webpanel.h"
#include "api_client.h"
#include "mic_rec.h"
#include "adsb.h"
#include "tools_screen.h"
#include "watch_display_geometry.h"
#include <LilyGoLib.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <lvgl.h>
#include <stdio.h>
#include <initializer_list>

// Every subsystem we can report + kill. Each has an is-running probe and a stop.
#include "meshtastic.h"
#include "esp_now_link.h"
#include "phone_link.h"
#include "scan_engine.h"
#include "evil_portal.h"
#include "flipper.h"
#include "flock.h"
#include "evil_twin.h"
#include "handshake.h"
#include "pager.h"
#include "deauther.h"
#include "cam_audit.h"
#include "pingsweep.h"
#include "mouse_hid.h"
#include "gps_screen.h"
#include "track_logger.h"

// ─── task table ──────────────────────────────────────────────────────────────
static bool wifi_on()   { return wifi_manager_powered(); }
static void wifi_off()  { radio_control_set_mode(RadioKind::Wifi,RadioMode::Off); }
static void gps_off(){radio_control_set_mode(RadioKind::Gps,RadioMode::Off);}
static void nfc_off(){radio_control_set_mode(RadioKind::Nfc,RadioMode::Off);}
static void mesh_off()  { lora_screen_set_powered(false); }
static void stop_generic(){lora_radio_screen_stop();subghz_radio_screen_stop();band_scanner_screen_stop();}
static bool audit_running(){return bpa_is_running()||drone_screen_is_active()||gatt_explorer_screen_is_active();}
static void stop_audit(){bpa_stop();drone_screen_stop();gatt_explorer_screen_stop();}
static void stop_bluetooth_manual(){radio_control_set_mode(RadioKind::Bluetooth,RadioMode::Off);}
static void stop_ble_advertiser(){ble_spoof_screen_stop();rid_spoof_screen_stop();}
static void espnow_off(){ esp_now_link_set_active(false); }
static bool maps_running(){return maps::scope_index_pending()||maps::tile_pending()||maps::search_build_running()||map_search_running();}
static void maps_stop(){maps::search_build_pause();map_search_stop();maps::stop_scope_index();}

struct Task { const char *name; bool (*running)(); void (*stop)(); };

static const Task TASKS[] = {
    { "WiFi (STA)",       wifi_on,                 wifi_off },
    { "NFC reader",       nfc_reader_powered,     nfc_off },
    { "GPS radio",        gps_screen_is_powered,   gps_off },
    { "LoRa / Meshtastic",meshtastic_is_active,    mesh_off },
    { "ESP-NOW link",     esp_now_link_is_active,  espnow_off },
    { "Phone link (BLE)", phone_link_active,       phone_link_stop },
    { "Bluetooth (manual)", bluetooth_manager_manual_powered, stop_bluetooth_manual },
    { "BLE Audit",         audit_running,           stop_audit },
    { "BLE test TX",       ble_advertiser_active,    stop_ble_advertiser },
    { "Scanner",          scan_engine_running,     scan_engine_stop },
    { "Evil Twin portal", evil_portal_running,     evil_portal_stop },
    { "Flipper scan",     flipper_is_running,      flipper_stop },
    { "Evil Twin detect", evil_twin_is_running,    evil_twin_stop },
    { "Pwn capture",      handshake_is_running,    handshake_stop },
    { "Generic radio",     subghz_active,           stop_generic },
    { "Pager",            pager_is_running,        pager_stop },
    { "Deauther",         deauther_is_running,     deauther_stop },
    { "Cam LAN audit",    cam_audit_is_running,    cam_audit_stop },
    { "Ping sweep",       pingsweep_is_running,    pingsweep_stop },
    { "Mouse HID (BLE)",  mouse_hid_is_running,    mouse_hid_stop },
    { "Panel", webpanel_is_running, webpanel_stop },
    { "Mic Rec", mic_rec_is_recording, mic_rec_stop },
    { "ADS-B Radar", adsb_is_running, adsb_stop },
    { "API client", api_client_running, api_client_stop },
    { "Maps", maps_running, maps_stop },
    { "Track Logger", track_logger_running, track_logger_stop },
};
#define NTASKS (int)(sizeof(TASKS) / sizeof(TASKS[0]))
unsigned task_manager_count(){return NTASKS;}
const char* task_manager_name(unsigned i){return i<NTASKS?TASKS[i].name:"";}
bool task_manager_running(unsigned i){return i<NTASKS&&TASKS[i].running&&TASKS[i].running();}
bool task_manager_stop(unsigned i){
    if(!task_manager_running(i)||!TASKS[i].stop)return false;
    TASKS[i].stop();return true;
}
bool task_manager_disconnects_panel(unsigned i){
    return i<NTASKS&&(TASKS[i].stop==wifi_off||TASKS[i].stop==webpanel_stop);
}
void task_manager_stop_all(bool preserve_transport){
    for(unsigned i=0;i<NTASKS;++i)
        if(!preserve_transport||!task_manager_disconnects_panel(i))task_manager_stop(i);
}
bool task_manager_radios_off(){
    task_manager_stop_all(false);
    bool ok=true;
    for(auto radio:{RadioKind::Wifi,RadioKind::Bluetooth,RadioKind::LoRa,RadioKind::Gps,RadioKind::Nfc})
        if(radio_mode(radio)!=RadioMode::Off&&!radio_control_set_mode(radio,RadioMode::Off))ok=false;
    return ok;
}

// Single UI-owner screen; rebuild only when the active inventory changes.
static lv_obj_t *s_screen=nullptr,*s_list=nullptr,*s_status=nullptr,*s_confirm=nullptr;
static lv_timer_t *s_timer=nullptr;
static bool s_active=false;
static uint32_t last_mask=UINT32_MAX;
static int requested=-1;
constexpr int stop_all_id=NTASKS,radio_off_id=NTASKS+1;
static_assert(NTASKS<32,"Task inventory mask must fit in 32 bits");

static void refresh();
bool task_manager_cancel_confirmation(){
    if(!s_confirm||!task_manager_is_active())return false;
    lv_obj_t* old=s_confirm;s_confirm=nullptr;requested=-1;
    lv_obj_delete(old);return true;
}
static lv_obj_t* make_button(lv_obj_t* parent,int width,int height,lv_color_t color,const char* text,lv_event_cb_t callback,void* data=nullptr){
    auto* b=lv_button_create(parent);
    lv_obj_set_size(b,width,height);
    lv_obj_set_style_radius(b,12,0);
    lv_obj_set_style_bg_color(b,color,0);
    lv_obj_set_style_pad_all(b,4,0);
    auto* l=lv_label_create(b);
    lv_obj_set_style_text_font(l,&lv_font_montserrat_18,0);
    lv_obj_set_style_text_color(l,lv_color_white(),0);
    lv_label_set_text(l,text);lv_obj_center(l);
    lv_obj_add_event_cb(b,callback,LV_EVENT_CLICKED,data);
    return b;
}
static void confirm_action(int action){
    if(s_confirm||!task_manager_is_active())return;
    if(action<0||action>radio_off_id||(action<NTASKS&&!task_manager_running(action)))return;
    requested=action;
    s_confirm=lv_obj_create(s_screen);lv_obj_set_size(s_confirm,lv_pct(100),lv_pct(100));lv_obj_center(s_confirm);
    lv_obj_set_style_bg_color(s_confirm,lv_color_black(),0);lv_obj_set_style_bg_opa(s_confirm,LV_OPA_80,0);
    lv_obj_set_style_border_width(s_confirm,0,0);lv_obj_set_style_pad_all(s_confirm,0,0);
    lv_obj_clear_flag(s_confirm,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(s_confirm,LV_OBJ_FLAG_CLICKABLE);
    auto* card=lv_obj_create(s_confirm);lv_obj_set_size(card,340,232);lv_obj_center(card);
    lv_obj_set_style_radius(card,18,0);lv_obj_set_style_bg_color(card,lv_color_make(0x20,0x24,0x2B),0);
    lv_obj_set_style_border_width(card,0,0);lv_obj_set_style_pad_all(card,10,0);lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(card);lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    lv_label_set_text(title,action==radio_off_id?"RADIO OFF":action==stop_all_id?"STOP ALL":"STOP TASK");
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,5);
    auto* message=lv_label_create(card);lv_obj_set_width(message,300);
    lv_obj_set_style_text_align(message,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_font(message,&lv_font_montserrat_18,0);
    lv_label_set_long_mode(message,LV_LABEL_LONG_WRAP);
    if(action==radio_off_id)lv_label_set_text(message,"Stop active tasks and turn all radios off? Panel will disconnect.");
    else if(action==stop_all_id)lv_label_set_text(message,"Stop all active tasks? Panel will disconnect.");
    else lv_label_set_text_fmt(message,"Stop %s?%s",TASKS[action].name,task_manager_disconnects_panel(action)?"\nPanel may disconnect.":"");
    lv_obj_align(message,LV_ALIGN_TOP_MID,0,48);
    auto* cancel=make_button(card,142,46,lv_color_make(0x40,0x4D,0x59),"Cancel",[](lv_event_t*){task_manager_cancel_confirmation();});
    lv_obj_align(cancel,LV_ALIGN_BOTTOM_MID,-77,-5);
    auto* yes=make_button(card,142,46,lv_color_make(0x99,0x32,0x32),"Confirm",[](lv_event_t*){
        const int selected=requested;
        if(!task_manager_cancel_confirmation())return;
        bool ok=true;
        if(selected==stop_all_id)task_manager_stop_all(false);
        else if(selected==radio_off_id)ok=task_manager_radios_off();
        else if(selected>=0&&selected<NTASKS)ok=task_manager_stop(selected);
        if(task_manager_is_active()){
            lv_label_set_text(s_status,ok?"Stop requested":"Busy / no longer running. Retry.");
            refresh();
        }
    });
    lv_obj_align(yes,LV_ALIGN_BOTTOM_MID,77,-5);
}
static void on_kill(lv_event_t* e){confirm_action(int(intptr_t(lv_event_get_user_data(e))));}
static void on_kill_all(lv_event_t*){confirm_action(stop_all_id);}
static void on_radios_off(lv_event_t*){confirm_action(radio_off_id);}

static void add_row(unsigned idx){
    auto* row=lv_obj_create(s_list);
    lv_obj_set_size(row,350,54);
    lv_obj_set_style_bg_color(row,lv_color_make(0x22,0x12,0x12),0);
    lv_obj_set_style_bg_opa(row,LV_OPA_COVER,0);
    lv_obj_set_style_radius(row,12,0);
    lv_obj_set_style_border_color(row,lv_color_make(0xCC,0x44,0x33),0);
    lv_obj_set_style_border_width(row,1,0);
    lv_obj_set_style_pad_all(row,8,0);
    lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(row,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row,on_kill,LV_EVENT_CLICKED,(void*)(intptr_t)idx);
    auto* nm=lv_label_create(row);lv_obj_set_width(nm,238);
    lv_obj_set_style_text_font(nm,&lv_font_montserrat_18,0);
    lv_obj_set_style_text_color(nm,lv_color_make(0xFF,0xAA,0x66),0);
    lv_label_set_text(nm,TASKS[idx].name);
    lv_obj_align(nm,LV_ALIGN_LEFT_MID,2,0);
    auto* k=lv_label_create(row);lv_obj_set_style_text_font(k,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(k,lv_color_make(0xFF,0x77,0x77),0);
    lv_label_set_text(k,LV_SYMBOL_CLOSE " STOP");lv_obj_align(k,LV_ALIGN_RIGHT_MID,-2,0);
}
static void refresh(){
    if(!s_list)return;
    uint32_t mask=0;
    for(unsigned i=0;i<NTASKS;++i)if(task_manager_running(i))mask|=uint32_t(1)<<i;
    if(mask==last_mask)return;
    last_mask=mask;
    lv_obj_clean(s_list);
    for(unsigned i=0;i<NTASKS;++i)if(mask&(uint32_t(1)<<i))add_row(i);
    if(!mask){
        auto* e=lv_label_create(s_list);
        lv_obj_set_style_text_font(e,&lv_font_montserrat_18,0);
        lv_obj_set_style_text_color(e,lv_color_make(0x44,0xCC,0x88),0);
        lv_label_set_text(e,LV_SYMBOL_OK " No active tasks");
        lv_obj_set_style_text_align(e,LV_TEXT_ALIGN_CENTER,0);
    }
}
static void on_timer(lv_timer_t*){if(task_manager_is_active()&&!s_confirm)refresh();}
static void on_gesture(lv_event_t* e){
    auto* indev=lv_event_get_indev(e);
    if(!s_confirm&&indev&&lv_indev_get_gesture_dir(indev)==LV_DIR_TOP){
        s_active=false;tools_screen_show();
    }
}
void task_manager_create(){
    if(s_screen)return;
    s_screen=owned_screen_create("Task Manager","Task Manager");
    lv_obj_set_style_bg_color(s_screen,lv_color_black(),0);
    lv_obj_set_style_bg_opa(s_screen,LV_OPA_COVER,0);
    lv_obj_clear_flag(s_screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_screen,on_gesture,LV_EVENT_GESTURE,nullptr);
    lv_obj_add_event_cb(s_screen,[](lv_event_t*){
        s_active=false;s_confirm=nullptr;s_list=nullptr;s_status=nullptr;requested=-1;
        if(s_timer){lv_timer_delete(s_timer);s_timer=nullptr;}
        auto* old=s_screen;s_screen=nullptr;lv_obj_delete_async(old);
    },LV_EVENT_SCREEN_UNLOADED,nullptr);
    auto* title=lv_label_create(s_screen);
    lv_obj_set_style_text_font(title,&lv_font_montserrat_28,0);
    lv_obj_set_style_text_color(title,lv_color_make(0xFF,0x9A,0x33),0);
    lv_label_set_text(title,"TASK MANAGER");lv_obj_align(title,LV_ALIGN_TOP_MID,0,20);
    auto* stop=make_button(s_screen,168,46,lv_color_make(0x88,0x22,0x22),"STOP ALL",on_kill_all);
    lv_obj_align(stop,LV_ALIGN_TOP_MID,-90,66);
    auto* radio=make_button(s_screen,168,46,lv_color_make(0x1D,0x7A,0x50),"RADIO OFF",on_radios_off);
    lv_obj_align(radio,LV_ALIGN_TOP_MID,90,66);
    s_status=lv_label_create(s_screen);lv_label_set_text(s_status,"Active tasks");
    lv_obj_set_style_text_font(s_status,&lv_font_montserrat_16,0);
    lv_obj_set_width(s_status,350);lv_obj_set_style_text_align(s_status,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(s_status,LV_ALIGN_TOP_MID,0,120);
    s_list=lv_obj_create(s_screen);
    lv_obj_set_size(s_list,370,WATCH_DISPLAY_HEIGHT-150-44);
    lv_obj_set_style_bg_opa(s_list,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(s_list,0,0);lv_obj_set_style_pad_all(s_list,4,0);
    lv_obj_set_style_pad_row(s_list,8,0);lv_obj_set_scroll_dir(s_list,LV_DIR_VER);
    lv_obj_set_flex_flow(s_list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_align(s_list,LV_ALIGN_TOP_MID,0,150);
    last_mask=UINT32_MAX;
    s_timer=lv_timer_create(on_timer,800,nullptr);
}
void task_manager_show(){
    if(!s_screen)task_manager_create();
    s_active=true;refresh();lv_scr_load(s_screen);
}
bool task_manager_is_active(){return s_active&&lv_screen_active()==s_screen;}
