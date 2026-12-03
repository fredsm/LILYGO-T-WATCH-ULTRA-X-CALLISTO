#include "flock.h"
#include "bt_analyze_screen.h"
#include "tool_policy.h"
#include "ble_pair_screen.h"
#include "ble_pair_audit.h"
#include "ble_signatures.h"
#include "ble_signature_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "storage_manager.h"
#include <LilyGoLib.h>
#include <string.h>
#include <stdio.h>

// Defined in tools_screen.cpp
void tools_screen_show();

static lv_obj_t *screen;
static lv_obj_t *status_label;
static lv_obj_t *list_box;
static lv_obj_t *inspector=nullptr,*inspector_body=nullptr,*inspector_status=nullptr;
static BpaDevice inspected{};
static lv_obj_t *btn_scan, *btn_scan_lbl;
static lv_obj_t *btn_clear, *btn_clear_lbl;

static int  s_last_shown = -1;
static bool s_pending_start = false;   // start BLE from the timer, after the screen shows

static lv_color_t risk_bg(BpaRisk r) {
    switch (r) {
    case BPA_RISK_HIGH: return lv_color_make(0x3a, 0x10, 0x10);
    case BPA_RISK_MED:  return lv_color_make(0x33, 0x21, 0x0a);
    default:            return lv_color_make(0x10, 0x28, 0x10);
    }
}
static lv_color_t risk_border(BpaRisk r) {
    switch (r) {
    case BPA_RISK_HIGH: return lv_color_make(0xcc, 0x33, 0x33);
    case BPA_RISK_MED:  return lv_color_make(0xcc, 0x88, 0x00);
    default:            return lv_color_make(0x33, 0xcc, 0x33);
    }
}
static lv_color_t risk_fg(BpaRisk r) {
    switch (r) {
    case BPA_RISK_HIGH: return lv_color_make(0xff, 0x55, 0x55);
    case BPA_RISK_MED:  return lv_color_make(0xff, 0xcc, 0x00);
    default:            return lv_color_make(0x00, 0xff, 0x00);
    }
}

static void inspect(const BpaDevice& d){
    inspected=d;
    char hex[187]={};for(unsigned i=0;i<d.raw_len&&i<62;++i)snprintf(hex+i*3,sizeof(hex)-i*3,"%02X ",d.raw[i]);
    char body[490];int used=snprintf(body,sizeof(body),"%s | %d dBm\n%u raw bytes\n%s\n\nSignature groups:",d.name[0]?d.name:"(no name)",int(d.rssi),unsigned(d.raw_len),hex);
    for(unsigned i=0;i<BLE_BUILTIN_COUNT&&used>0&&size_t(used)<sizeof(body);++i)if(d.signature_mask&(1u<<i))used+=snprintf(body+used,sizeof(body)-used,"\n%s",ble_builtin_label(BleBuiltin(i)));
    if(!d.signature_mask&&used>0&&size_t(used)<sizeof(body))snprintf(body+used,sizeof(body)-used," none");
    lv_label_set_text(inspector_body,body);lv_label_set_text(inspector_status,"Local snapshot only");
    lv_obj_clear_flag(inspector,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(inspector);
}
static void build_list()
{
    lv_obj_clean(list_box);
    int n = bpa_count();
    if (n == 0) {
        lv_obj_t *l = lv_label_create(list_box);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_16, LV_PART_MAIN);
        lv_obj_set_style_text_color(l, lv_color_make(0x00, 0x66, 0x00), LV_PART_MAIN);
        lv_label_set_text(l, bpa_is_running() ? "Listening..." : "Tap SCAN");
        return;
    }
    for (int i = 0; i < n; i++) {
        BpaDevice d;
        if (!bpa_get(i, &d)) continue;

        lv_obj_t *card = lv_obj_create(list_box);
        lv_obj_set_width(card, lv_pct(100));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(card, risk_bg(d.risk), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(card, risk_border(d.risk), LV_PART_MAIN);
        lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(card, 6, LV_PART_MAIN);
        lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN);
        lv_obj_set_style_pad_row(card, 2, LV_PART_MAIN);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_layout(card, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

        lv_obj_t *l1 = lv_label_create(card);
        lv_obj_set_style_text_font(l1, &lv_font_montserrat_20, LV_PART_MAIN);
        lv_obj_set_style_text_color(l1, risk_fg(d.risk), LV_PART_MAIN);
        lv_label_set_text(l1, d.name[0] ? d.name : "(no name)");
        if(d.name[0]){
            auto* save=lv_btn_create(card);lv_obj_set_size(save,160,30);
            auto* caption=lv_label_create(save);lv_label_set_text(caption,"Save as signature");lv_obj_center(caption);
            lv_obj_add_event_cb(save,[](lv_event_t* ev){
                auto* b=static_cast<lv_obj_t*>(lv_event_get_target(ev));auto* card=lv_obj_get_parent(b);
                char name[24];snprintf(name,sizeof(name),"%s",lv_label_get_text(lv_obj_get_child(card,0)));
                ble_pair_screen_stop();ble_signature_screen_prefill(name);
            },LV_EVENT_CLICKED,nullptr);
        }

        char line[64];
        snprintf(line, sizeof(line), "%02X:%02X:%02X:%02X:%02X:%02X  %d dBm",
                 d.mac[0], d.mac[1], d.mac[2], d.mac[3], d.mac[4], d.mac[5], (int)d.rssi);
        lv_obj_t *l2 = lv_label_create(card);
        lv_obj_set_style_text_font(l2, &lv_font_montserrat_14, LV_PART_MAIN);
        lv_obj_set_style_text_color(l2, lv_color_make(0xaa, 0xaa, 0xaa), LV_PART_MAIN);
        lv_label_set_text(l2, line);

        char tags[64];
        bpa_tags(&d, tags, sizeof(tags));
        lv_obj_t *l3 = lv_label_create(card);
        lv_obj_set_style_text_font(l3, &lv_font_montserrat_14, LV_PART_MAIN);
        lv_obj_set_style_text_color(l3, risk_border(d.risk), LV_PART_MAIN);
        lv_label_set_text(l3, tags);
        if(d.signature_mask){
            auto* match=lv_label_create(card);char groups[120]{};size_t used=0;
            for(unsigned j=0;j<BLE_BUILTIN_COUNT;++j)if(d.signature_mask&(1u<<j)){
                int n=snprintf(groups+used,sizeof(groups)-used,"%s%s",used?", ":"",ble_builtin_label(BleBuiltin(j)));
                if(n<0||size_t(n)>=sizeof(groups)-used)break;used+=size_t(n);
            }
            lv_label_set_text(match,groups);lv_obj_set_width(match,lv_pct(100));lv_label_set_long_mode(match,LV_LABEL_LONG_WRAP);
        }
        if(auto* vendor=flock_classify(d.mac,d.name)){
            auto* match=lv_label_create(card);lv_obj_set_width(match,lv_pct(100));
            lv_label_set_long_mode(match,LV_LABEL_LONG_WRAP);lv_label_set_text_fmt(match,"Possible vendor match: %s",vendor);
        }
        auto* inspect_btn=lv_btn_create(card);lv_obj_set_size(inspect_btn,160,34);
        auto* cap=lv_label_create(inspect_btn);lv_label_set_text(cap,"Inspect advert");lv_obj_center(cap);
        // Copy the displayed MAC into button-owned user data so re-sorting
        // cannot inspect a different device.
        auto* mac=lv_malloc(6);if(mac){memcpy(mac,d.mac,6);
            lv_obj_add_event_cb(inspect_btn,[](lv_event_t* ev){
                BpaDevice current{};if(bpa_get_by_mac(static_cast<const uint8_t*>(lv_event_get_user_data(ev)),&current))inspect(current);
            },LV_EVENT_CLICKED,mac);
            lv_obj_add_event_cb(inspect_btn,[](lv_event_t* ev){lv_free(lv_event_get_user_data(ev));},LV_EVENT_DELETE,mac);
        }
    }
}

static void update_status()
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%s  -  %d devices",
             bpa_is_running() ? "Listening" : "Stopped", bpa_count());
    lv_label_set_text(status_label, buf);
    lv_obj_set_style_text_color(status_label,
        bpa_is_running() ? lv_color_make(0x00, 0x99, 0x00) : lv_color_make(0x88, 0x88, 0x88),
        LV_PART_MAIN);
}

static void update_buttons()
{
    lv_label_set_text(btn_scan_lbl, bpa_is_running() ? "STOP" : "SCAN");
    lv_obj_set_style_bg_color(btn_scan,
        bpa_is_running() ? lv_color_make(0x88, 0x22, 0x22) : lv_color_make(0x00, 0x88, 0xcc),
        LV_PART_MAIN);
}

static void on_scan_btn(lv_event_t *)
{
    if (bpa_is_running()) bpa_stop();
    else                  bpa_start();
    s_last_shown = -1;
    update_status();
    update_buttons();
}

static void on_clear_btn(lv_event_t *)
{
    bpa_clear();
    s_last_shown = -1;
    build_list();
    update_status();
}

static void on_refresh(lv_timer_t *)
{
    if (lv_screen_active() != screen) return;
    if (s_pending_start) {           // screen is up now — safe to bring BLE up
        s_pending_start = false;
        bpa_start();
        update_status();
        update_buttons();
        return;
    }
    int n = bpa_count();
    // Rebuild when the population changes (new device) — avoids constant
    // relayout/scroll-reset while nothing new is heard.
    if (n != s_last_shown) {
        s_last_shown = n;
        build_list();
        update_status();
    }
}

static void on_gesture(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_indev(e);
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_TOP) {
        ble_pair_screen_stop();
        tools_screen_show();
    }
}

static lv_obj_t *make_button(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                             lv_color_t bg, lv_obj_t **label_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_color(l, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_center(l);
    if (label_out) *label_out = l;
    return b;
}

void ble_pair_screen_create()
{
    screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(screen, 0, LV_PART_MAIN);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_label_set_text(title, "BLE Audit");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *warn = lv_label_create(screen);
    lv_obj_set_style_text_font(warn, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(warn, lv_color_make(0x66, 0x88, 0x66), LV_PART_MAIN);
    lv_label_set_text(warn, "Passive - never connects or pairs");
    lv_obj_align(warn, LV_ALIGN_TOP_MID, 0, 58);

    status_label = lv_label_create(screen);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_label_set_text(status_label, "Tap SCAN");
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 0, 82);

    lv_obj_t *btn_row = lv_obj_create(screen);
    lv_obj_set_size(btn_row, 404, 50);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btn_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(btn_row, LV_ALIGN_TOP_MID, 0, 108);

    btn_scan = make_button(btn_row, 196, 48, lv_color_make(0x00, 0x88, 0xCC), &btn_scan_lbl);
    lv_obj_align(btn_scan, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_add_event_cb(btn_scan, on_scan_btn, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(btn_scan_lbl, "SCAN");

    btn_clear = make_button(btn_row, 196, 48, lv_color_make(0x44, 0x44, 0x44), &btn_clear_lbl);
    lv_obj_align(btn_clear, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_add_event_cb(btn_clear, on_clear_btn, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(btn_clear_lbl, "CLEAR");

    list_box = lv_obj_create(screen);
    lv_obj_set_size(list_box, 404, 172);
    lv_obj_align(list_box, LV_ALIGN_TOP_MID, 0, 168);
    lv_obj_set_style_bg_color(list_box, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(list_box, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(list_box, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(list_box, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(list_box, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_row(list_box, 6, LV_PART_MAIN);
    lv_obj_set_scroll_dir(list_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_layout(list_box, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(list_box, LV_FLEX_FLOW_COLUMN);

    lv_obj_t* sig=make_button(screen,360,43,lv_color_make(0x16,0x47,0x3f),nullptr);
    lv_label_set_text(lv_obj_get_child(sig,0),"Signatures / Monitor");lv_obj_align(sig,LV_ALIGN_BOTTOM_MID,0,-65);
    lv_obj_add_event_cb(sig,[](lv_event_t*){ble_pair_screen_stop();ble_signature_screen_show();},LV_EVENT_CLICKED,nullptr);
    auto* activity=make_button(screen,360,40,lv_color_hex(0x16473f),nullptr);
    lv_label_set_text(lv_obj_get_child(activity,0),"BLE Activity");lv_obj_align(activity,LV_ALIGN_BOTTOM_MID,0,-113);
    lv_obj_add_event_cb(activity,[](lv_event_t*){ble_pair_screen_stop();bt_analyze_screen_show();},LV_EVENT_CLICKED,nullptr);
    auto* drone=make_button(screen,174,42,lv_color_hex(0x16473f),nullptr);
    lv_label_set_text(lv_obj_get_child(drone,0),"Drone ID");lv_obj_align(drone,LV_ALIGN_BOTTOM_LEFT,25,-15);
    lv_obj_add_event_cb(drone,[](lv_event_t*){ble_pair_screen_stop();drone_screen_show();},LV_EVENT_CLICKED,nullptr);
    auto* gatt=make_button(screen,174,42,lv_color_hex(0x16473f),nullptr);
    lv_label_set_text(lv_obj_get_child(gatt,0),"GATT Explorer");lv_obj_align(gatt,LV_ALIGN_BOTTOM_RIGHT,-25,-15);
    lv_obj_add_event_cb(gatt,[](lv_event_t*){if(ble_signatures_monitoring()){lv_label_set_text(status_label,"Stop signature monitor first");return;}ble_pair_screen_stop();gatt_explorer_screen_show();},LV_EVENT_CLICKED,nullptr);
    inspector=lv_obj_create(screen);lv_obj_set_pos(inspector,20,70);lv_obj_set_size(inspector,370,355);
    lv_obj_set_style_bg_color(inspector,lv_color_hex(0x142523),0);lv_obj_set_style_pad_all(inspector,8,0);
    lv_obj_set_flex_flow(inspector,LV_FLEX_FLOW_COLUMN);
    auto* h=lv_label_create(inspector);lv_label_set_text(h,"Advertisement inspector");
    inspector_body=lv_label_create(inspector);lv_obj_set_width(inspector_body,lv_pct(100));lv_label_set_long_mode(inspector_body,LV_LABEL_LONG_WRAP);
    inspector_status=lv_label_create(inspector);lv_obj_set_width(inspector_status,lv_pct(100));
    auto* save=make_button(inspector,300,40,lv_color_hex(0x16473f),nullptr);lv_label_set_text(lv_obj_get_child(save,0),"Save raw snapshot");
    lv_obj_add_event_cb(save,[](lv_event_t*){
        char raw[196];int n=snprintf(raw,sizeof(raw),"ADV ");
        for(unsigned i=0;i<inspected.raw_len&&i<62;++i)n+=snprintf(raw+n,sizeof(raw)-n,"%02X ",inspected.raw[i]);
        raw[n++]='\n';
        bool ok=inspected.raw_len&&storage_submit_write("/BLE/advertisements.txt",raw,n,StorageMode::Append);
        lv_label_set_text(inspector_status,ok?"Snapshot queued to SD":"SD unavailable / empty");
    },LV_EVENT_CLICKED,nullptr);
    auto* close=make_button(inspector,300,40,lv_color_hex(0x16473f),nullptr);lv_label_set_text(lv_obj_get_child(close,0),"Close");
    lv_obj_add_event_cb(close,[](lv_event_t*){lv_obj_add_flag(inspector,LV_OBJ_FLAG_HIDDEN);},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_flag(inspector,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(screen,[](lv_event_t*){ble_pair_screen_stop();lv_obj_add_flag(inspector,LV_OBJ_FLAG_HIDDEN);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_obj_add_event_cb(screen, on_gesture, LV_EVENT_GESTURE, NULL);
    lv_timer_create(on_refresh, 500, NULL);
}

void ble_pair_screen_show()
{
    if(!tool_policy_enabled("BLE Audit"))return;
    s_last_shown = -1;
    build_list();
    update_status();
    update_buttons();
    lv_scr_load(screen);         // switch to the screen FIRST — doing the heavy
    s_pending_start = true;      // bpa_start() before this blocked the change
    Serial.println("[BPA] show: screen loaded");
}

void ble_pair_screen_stop()
{
    s_pending_start=false;
    if(!ble_signatures_monitoring())bpa_stop();
}

bool ble_pair_screen_is_active()
{
    return lv_screen_active() == screen;
}
