#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "rid_spoof_screen.h"
#include "ble_spoof_screen.h"
#include <LilyGoLib.h>
#include "bluetooth_manager.h"
#include <string.h>
#include <stdio.h>



void tools_screen_show();

static lv_obj_t *s_scr, *status_label, *id_label, *btn, *btn_lbl;
static constexpr auto owner=BleOwner::RemoteIdTest;
static bool s_spoofing=false,s_releasing=false;
static constexpr char s_fake_id[]="1337-TEST-RID-0001";
static constexpr uint32_t duration_ms=30000;
static uint32_t started=0;

// Fixed synthetic Basic-ID lab fixture. No user-supplied identity, address
// rotation, or open-ended transmission. NimBLE duration is independent of the UI.
static bool spoof_start(){
    uint8_t raw[30]={29,0x16,0xfa,0xff,0x0d,0x02,0x21};
    memcpy(raw+7,s_fake_id,sizeof(s_fake_id)-1);
    return ble_advertiser_start(owner,raw,sizeof(raw),100,duration_ms);
}
static void set_btn(bool on){
    lv_label_set_text(btn_lbl,on?"STOP":"TRANSMIT");
    lv_obj_set_style_bg_color(btn,on?lv_color_hex(0x992222):lv_color_hex(0x0088cc),LV_PART_MAIN);
    lv_label_set_text(status_label,on?"Lab test active (30 s max)":"Ready - 30 s test");
}
void rid_spoof_screen_stop(){
    if(s_spoofing&&ble_exclusive_owner()==owner)s_releasing=!ble_exclusive_release(owner);
    s_spoofing=false;
}
static void on_btn(lv_event_t*){
    if(s_releasing)return;
    if(s_spoofing){rid_spoof_screen_stop();set_btn(false);return;}
    if(!tool_policy_enabled("tool:ble-spoof/rid"))return;
    if(!spoof_start()){lv_label_set_text(status_label,"BLE busy or test start failed");return;}
    s_spoofing=true;started=millis();set_btn(true);
}
static void on_refresh(lv_timer_t*){
    if(s_releasing){if(ble_exclusive_owner()!=owner)s_releasing=false;else return;}
    if(!s_spoofing)return;
    if(lv_scr_act()!=s_scr||!ble_advertiser_active(owner)||millis()-started>=duration_ms){
        rid_spoof_screen_stop();set_btn(false);
    }
}
void rid_spoof_screen_create()
{
    s_scr = owned_screen_create("tool:ble-spoof/rid","rid spoof");
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_scr, 0, LV_PART_MAIN);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(s_scr);
    lv_obj_set_style_text_color(title, lv_color_make(0x33,0xcc,0xff), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_40, LV_PART_MAIN);
    lv_label_set_text(title, "RID Spoof");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);

    lv_obj_t *sub = lv_label_create(s_scr);
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(sub, lv_color_make(0x66,0x88,0x99), LV_PART_MAIN);
    lv_label_set_text(sub, "Synthetic Remote ID - controlled RF lab only");
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 78);

    id_label = lv_label_create(s_scr);
    lv_obj_set_style_text_font(id_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(id_label, lv_color_make(0xaa,0xdd,0xff), LV_PART_MAIN);
    lv_label_set_text_fmt(id_label, "ID: %s", s_fake_id);
    lv_obj_align(id_label, LV_ALIGN_CENTER, 0, -20);

    status_label = lv_label_create(s_scr);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x88,0x88,0x88), LV_PART_MAIN);
    lv_label_set_text(status_label, "Ready");
    lv_obj_align(status_label, LV_ALIGN_CENTER, 0, 20);

    btn = lv_obj_create(s_scr);
    lv_obj_set_size(btn, 280, 70);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -70);
    lv_obj_set_style_radius(btn, 12, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, lv_color_make(0x00,0x88,0xcc), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, on_btn, LV_EVENT_CLICKED, NULL);
    btn_lbl = lv_label_create(btn);
    lv_obj_set_style_text_color(btn_lbl, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(btn_lbl, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_label_set_text(btn_lbl, "TRANSMIT");
    lv_obj_center(btn_lbl);

    lv_obj_add_event_cb(s_scr,[](lv_event_t*){rid_spoof_screen_stop();},LV_EVENT_SCREEN_UNLOADED,nullptr);

    lv_timer_create(on_refresh, 200, NULL);
}

void rid_spoof_screen_show()
{
    if(!tool_policy_enabled("tool:ble-spoof/rid"))return;
    s_spoofing = false;
    set_btn(false);
    lv_scr_load(s_scr);

}

bool rid_spoof_screen_is_active() { return lv_scr_act() == s_scr; }
