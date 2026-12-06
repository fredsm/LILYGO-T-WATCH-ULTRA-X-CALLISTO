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
#include "webpanel.h"
#include "api_client.h"
#include "mic_rec.h"
#include "adsb.h"
#include "diagnostics_screen.h"
#include "status_cache.h"
#include "tools_screen.h"
#include <LilyGoLib.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <lvgl.h>
#include <stdio.h>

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
};
#define NTASKS (int)(sizeof(TASKS) / sizeof(TASKS[0]))
unsigned task_manager_count(){return NTASKS;}
const char* task_manager_name(unsigned i){return i<NTASKS?TASKS[i].name:"";}
bool task_manager_running(unsigned i){return i<NTASKS&&TASKS[i].running&&TASKS[i].running();}
bool task_manager_stop(unsigned i){if(i>=NTASKS||!TASKS[i].stop)return false;TASKS[i].stop();return true;}

// ─── widgets ─────────────────────────────────────────────────────────────────
static lv_obj_t   *s_screen = nullptr;
static lv_obj_t   *s_batt   = nullptr;
static lv_obj_t   *s_list   = nullptr;
static lv_timer_t *s_timer  = nullptr;
static bool        s_active = false;

static void refresh();

static void on_kill(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx >= 0 && idx < NTASKS && TASKS[idx].stop) TASKS[idx].stop();
    refresh();
}

static void on_kill_all(lv_event_t *)
{
    for (int i = 0; i < NTASKS; i++)
        if (TASKS[i].running && TASKS[i].running() && TASKS[i].stop) TASKS[i].stop();
    refresh();
}

// Battery saver: stop every task, then hard-off the radios/rails that the
// per-task stops don't fully cut (NFC rail left on by the reader screens,
// WiFi controller, LoRa idle, GPS rail). BLE tears itself down once the last
// consumer/holder is stopped above (refcount in ble_stack_release()).
static void radios_off(lv_event_t *)
{
    for (int i = 0; i < NTASKS; i++)
        if (TASKS[i].running && TASKS[i].running() && TASKS[i].stop) TASKS[i].stop();

    radio_control_set_mode(RadioKind::Wifi,RadioMode::Off);
    radio_control_set_mode(RadioKind::Bluetooth,RadioMode::Off);
    radio_control_set_mode(RadioKind::LoRa,RadioMode::Off);
    radio_control_set_mode(RadioKind::Gps,RadioMode::Off);
    radio_control_set_mode(RadioKind::Nfc,RadioMode::Off);

    refresh();
}

static lv_obj_t *make_action_btn(lv_obj_t *parent, int xo, lv_color_t col,
                                 const char *txt, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_set_size(b, 190, 46);
    lv_obj_set_style_radius(b, 23, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, col, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 0, LV_PART_MAIN);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, xo, -14);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_18, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    return b;
}

static void add_row(int idx)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_set_size(row, 384, 52);
    lv_obj_set_style_bg_color(row, lv_color_make(0x12, 0x0A, 0x0A), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 12, LV_PART_MAIN);
    lv_obj_set_style_border_color(row, lv_color_make(0xCC, 0x44, 0x33), LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_left(row, 14, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, on_kill, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    lv_obj_t *nm = lv_label_create(row);
    lv_obj_set_style_text_font(nm, &lv_font_montserrat_18, LV_PART_MAIN);
    lv_obj_set_style_text_color(nm, lv_color_make(0xFF, 0xAA, 0x66), LV_PART_MAIN);
    lv_label_set_text(nm, TASKS[idx].name);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, 4, 0);

    lv_obj_t *k = lv_label_create(row);
    lv_obj_set_style_text_font(k, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(k, lv_color_make(0xFF, 0x44, 0x44), LV_PART_MAIN);
    lv_label_set_text(k, LV_SYMBOL_CLOSE "  STOP");
    lv_obj_align(k, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_add_flag(k, LV_OBJ_FLAG_EVENT_BUBBLE);
}

static void refresh()
{
    int pct = status_cache_battery_percent();
    lv_label_set_text_fmt(s_batt, LV_SYMBOL_BATTERY_FULL "  %d%%%s",
                          pct, status_cache_charging() ? "  " LV_SYMBOL_CHARGE : "");

    lv_obj_clean(s_list);
    int active = 0;
    for (int i = 0; i < NTASKS; i++)
        if (TASKS[i].running && TASKS[i].running()) { add_row(i); active++; }

    if (active == 0) {
        lv_obj_t *e = lv_label_create(s_list);
        lv_obj_set_style_text_font(e, &lv_font_montserrat_16, LV_PART_MAIN);
        lv_obj_set_style_text_color(e, lv_color_make(0x00, 0x99, 0x55), LV_PART_MAIN);
        lv_label_set_text(e, LV_SYMBOL_OK "  Everything is off.\n\nNo active radios or scans:\nsaving battery.");
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    }
}

static void on_timer(lv_timer_t *) { if (task_manager_is_active()) refresh(); }

static void on_gesture(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_indev(e);
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_TOP) {
        s_active = false;
        tools_screen_show();
    }
}

void task_manager_create()
{
    if(s_screen)return;
    s_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_screen, on_gesture, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(s_screen,[](lv_event_t*){
        s_active=false;
        if(s_timer){lv_timer_delete(s_timer);s_timer=nullptr;}
        auto* old=s_screen;s_screen=nullptr;
        lv_obj_delete_async(old);
    },LV_EVENT_SCREEN_UNLOADED,nullptr);

    lv_obj_t *title = lv_label_create(s_screen);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_make(0xFF, 0x9A, 0x33), LV_PART_MAIN);
    lv_label_set_text(title, "TASK MANAGER");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);   // centred (was TOP_LEFT → clipped)

    s_batt = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_batt, &lv_font_montserrat_18, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_batt, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_label_set_text(s_batt, "");
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 18, 52);
    auto* diag = lv_button_create(s_screen);
    lv_obj_set_size(diag, 154, 32);
    lv_obj_align(diag, LV_ALIGN_TOP_RIGHT, -12, 48);
    auto* diag_label = lv_label_create(diag);
    lv_label_set_text(diag_label, "Diagnostics");
    lv_obj_center(diag_label);
    lv_obj_add_event_cb(diag, [](lv_event_t*) { s_active=false; diagnostics_screen_show(); }, LV_EVENT_CLICKED, nullptr);

    s_list = lv_obj_create(s_screen);
    lv_obj_set_size(s_list, 404, 340);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_list, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_list, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_list, 8, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 84);

    // Due azioni in fondo: STOP ALL (ferma i task) e RADIO OFF (taglia le radio
    // + rail per la batteria).
    make_action_btn(s_screen, -100, lv_color_make(0x88, 0x22, 0x22),
                    LV_SYMBOL_POWER "  STOP ALL", on_kill_all);
    make_action_btn(s_screen, +100, lv_color_make(0x1D, 0x7A, 0x50),
                    LV_SYMBOL_BATTERY_FULL "  RADIO OFF", radios_off);

    s_timer = lv_timer_create(on_timer, 800, NULL);
}

void task_manager_show()
{
    if (!s_screen) task_manager_create();
    s_active = true;
    refresh();
    lv_scr_load(s_screen);
}

bool task_manager_is_active() { return s_active && lv_screen_active()==s_screen; }
