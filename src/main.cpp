#include "network_access.h"
#include "assist_manager.h"
#include "gps_navigation_screen.h"
#include "api_tools_screen.h"
#include "car_screen.h"
#include "subghz_manager.h"
#include "subghz_radio_screen.h"
#include "lora_radio_screen.h"
#include "task_policy.h"
#include "edge_navigation.h"
#include "navigation_buttons.h"
#include "panel_screen_share.h"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#include "json_session.h"
#endif
#include "radio_manager.h"
#include "radio_control.h"
#include "wifi_manager.h"
#include <Arduino.h>
#include <WiFi.h>
#include <LilyGoLib.h>
#include <LV_Helper.h>
#include "power_manager.h"
#include "battery_leaf.h"
#include "motion_wake.h"
#include "esp_wifi.h"
#include <esp_system.h>   // esp_reset_reason() — boot diagnostic
#include <time.h>
#include <math.h>
#include "tech_art.h"         // shared circuit and security artwork
#include "scan_screen.h"
#include "scan_engine.h"
#include "scan_radio.h"       // unified Scanner: time-sliced WiFi/BLE radio scheduler
#include "evil_portal.h"      // Evil Twin: captive-portal pump (no-op unless up)
#include "wifi_creds.h"       // remembered WiFi credentials, brokered by Vault
#include "gps_screen.h"
#include "lora_screen.h"
#include "meshtastic.h"
#include "meshtastic_screen.h"
#include "nodes_screen.h"
#include "send_message_screen.h"
#include "map_screen.h"
#include "map_saved_places_screen.h"
#include "configuration_screen.h"
#include "channels_screen.h"
#include "settings_screen.h"
#include "layout_manager_screen.h"
#include "screenshot.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "watch_display_geometry.h"
#include "layout_config.h"
#include "layout_remote.h"
#include "camera_screen.h"
#include "deauther_screen.h"
#include "arp_mitm_screen.h"
#include "ble_pair_screen.h"
#include "ble_signature_screen.h"
#include "ble_spoof_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "rid_spoof_screen.h"
#include "mifare_screen.h"
#include "badusb_screen.h"
#include "waterfall_screen.h"
#include "wpa3_sae_screen.h"
#include "espnow_screen.h"
#include "esp_now_link.h"
#include "onboarding.h"
#include "weather.h"
#include "timezone.h"
#include "date_time_screen.h"
#include "pager_screen.h"
#include "pager.h"
#include "mouse_screen.h"
#include "usb_sd.h"
#include "usb_sd_screen.h"
#include "sd_manager_screen.h"
#include "encryption_screen.h"
#include "vault_manager.h"
#include "vault_screen.h"
#include "idwallet_screen.h"
#include "encryption_manager.h"
#include "wifi_screen.h"
#include "wifi_audit_screen.h"
#include "wifi_arp_screen.h"
#include "wifi_lan_screen.h"
#include "wifi_diagnostics_screen.h"
#include "wifi_radio_screen.h"
#include "bluetooth_screen.h"
#include "analyze_screen.h"
#include "radio_analyze_screen.h"
#include "bt_analyze_screen.h"
#include "band_scanner_screen.h"
#include "pingsweep.h"
#include "portscan.h"
#include "portscan_screen.h"
#include "wardriver_screen.h"
#include "nfc_screen.h"
#include "nfc_diagnostics_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_saved_screen.h"
#include "nfc_write_screen.h"
#include "nfc_memory_screen.h"
#include "stopwatch_screen.h"
#include "timer_screen.h"
#include "alarm.h"
#include "alarm_screen.h"
#include "calendar_screen.h"
#include "time_screen.h"
#include "quick_controls_screen.h"
#include "diagnostics_manager.h"
#include "diagnostic_log.h"
#include "crash_history.h"
#include "flash_preferences.h"
#include "screen_owner.h"
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "qspi_display.h"
#include "event_manager.h"
#include "ui_scheduler.h"
#include "gps_service.h"
#include "map_tile_loader.h"
#include "status_cache.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "idwallet.h"
#include "diagnostics_screen.h"
#include "task_manager.h"
#include "api_client.h"
#include "pin_lock_screen.h"
#include "airtag.h"
#include "flipper.h"
#include "skimmer.h"
#include "evil_twin.h"
#include "evil_twin_screen.h"
#include "flock.h"
#include "threat_radar.h"
#include "threat_radar_screen.h"
#include "adsb_screen.h"
#include "mic_screen.h"
#include "mic_rec.h"
#include "webpanel_screen.h"
#include "webpanel.h"
#include "firmware_version.h"
#include "config_backup.h"
#include "console.h"
#include "phone_link.h"
#include "mouse_hid.h"
#include "boot_recovery.h"
#include "startup_trace.h"
#include "fault_recovery.h"
#include "handshake.h"
#include "nfc_icon.h"

// Arduino's weak stack-size hook runs before setup() and loop() are created.
// Allocate the UI stack once at boot; no live task resizing or extra task.
SET_LOOP_TASK_STACK_SIZE(UI_STACK_CAPACITY_BYTES)

static lv_obj_t *clock_screen;
static lv_obj_t *time_label;
static lv_obj_t *ampm_label;
static int clock_text_scale=LV_SCALE_NONE;
static lv_span_t *s_span_hours;
static lv_span_t *s_span_colon;
static lv_span_t *s_span_rest;
static lv_obj_t *date_label;
static lv_obj_t *gps_indicator;
static lv_obj_t *wardriver_container;
static lv_obj_t *wardriver_wifi_label;
static lv_obj_t *wardriver_bt_label;
static lv_obj_t *wifi_indicator;
static lv_obj_t *bt_indicator;
static lv_obj_t *sd_indicator;
static lv_obj_t *nfc_indicator;
static lv_obj_t *lora_container;
static lv_obj_t *lora_arc;
static lv_obj_t *lora_ball;
static lv_obj_t *lora_stick;
static lv_obj_t *analog_container;
static lv_obj_t *hand_hour;
static lv_obj_t *hand_min;
static lv_obj_t *hand_sec;
static lv_obj_t *tech_logo      = nullptr;   // circuit emblem on the digital face
static lv_obj_t *weather_widget = nullptr;
static lv_obj_t *weather_label  = nullptr;
static lv_obj_t *weather_insight = nullptr;
static lv_obj_t *weather_reading = nullptr;
static bool      analog_face = false;
static uint32_t last_update_ms   = 0;
static bool     clock_12h        = true;
static bool     clock_show_day   = true;
static bool     clock_show_date  = true;
static bool     clock_show_ampm  = true;
static bool     clock_show_secs  = true;
static bool     clock_vibrate    = false;

// Battery widget objects
static lv_obj_t *bat_fill;
static lv_obj_t *bat_label;

// Bell glyph shown to the left of the battery when the alarm is enabled.
static lv_obj_t *alarm_indicator;
static lv_obj_t *bat_nub;
static battery_leaf::Indicator clock_leaf;

// Small green icons drawn next to the battery while a timer is counting
// down or the stopwatch is running. Built from primitives (ring + knob +
// hand) because LV_SYMBOL_* has no clock glyph.
static lv_obj_t *timer_indicator;
static lv_obj_t *stopwatch_indicator;

// Compact unread badge shown in the top status row to the left of the
// LoRa icon. Hidden when unread count is zero. The previous bottom-row
// envelope + count duplicated this number, so it was removed.
static lv_obj_t *mesh_top_count_label;

// AirTag sniffer indicator (above battery, shown only while scanner is active)
static lv_obj_t *airtag_indicator;
static lv_obj_t *airtag_count_label;

// Flipper Zero detector indicator (next to AirTag indicator)
static lv_obj_t *flipper_indicator;
static lv_obj_t *flipper_count_label;

// Card-skimmer detector indicator (next to Flipper indicator)
static lv_obj_t *skimmer_indicator;
static lv_obj_t *skimmer_count_label;

// Evil-twin WiFi attack indicator (next to Skimmer indicator)
static lv_obj_t *evil_twin_indicator;
static lv_obj_t *evil_twin_count_label;

// Flock/OUI surveillance-device indicator (left of AirTag indicator)
static lv_obj_t *flock_indicator;
static lv_obj_t *flock_count_label;

// Battery body geometry (pixels)
static constexpr int BAT_W      = 60;                       // halved from 120
static constexpr int BAT_H      = 20;
static constexpr int BAT_BORDER = 2;
static constexpr int BAT_INNER_W = BAT_W - 2 * BAT_BORDER;  // 56
static constexpr int BAT_INNER_H = BAT_H - 2 * BAT_BORDER;  // 16
static constexpr int BAT_NUB_W  = 10;
static constexpr int BAT_NUB_H  = 10;                       // scaled with body

static lv_color_t bat_color(int pct)
{
    // Dimmed ~50% from the previous palette so the fill doesn't dominate
    // the clock face. Same hue intent (green / yellow / red / dark red),
    // just lower luminance.
    if (pct >= 51) return lv_color_make(0x11, 0x66, 0x11); // dim green   (51-100)
    if (pct >= 35) return lv_color_make(0x99, 0x77, 0x00); // dim yellow  (35-50)
    if (pct >= 15) return lv_color_make(0x99, 0x22, 0x22); // dim red     (15-34)
    return             lv_color_make(0x55, 0x00, 0x00);    // very dark red (0-14)
}

static void build_battery_widget(lv_obj_t *screen)
{
    // Transparent container sized to hold body + nub
    lv_obj_t *container = lv_obj_create(screen);
    lv_obj_set_size(container, BAT_W + BAT_NUB_W, BAT_H);
    lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(container, 0, LV_PART_MAIN);
    lv_obj_clear_flag(container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(container, LV_ALIGN_BOTTOM_MID, 0, -10);

    // Battery body: black fill, white border, rounded corners
    lv_obj_t *bat_body = lv_obj_create(container);
    lv_obj_set_pos(bat_body, 0, 0);
    lv_obj_set_size(bat_body, BAT_W, BAT_H);
    lv_obj_set_style_bg_color(bat_body, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bat_body, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(bat_body, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_border_width(bat_body, BAT_BORDER, LV_PART_MAIN);
    lv_obj_set_style_radius(bat_body, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bat_body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(bat_body, LV_OBJ_FLAG_SCROLLABLE);

    // Fill bar — child of bat_body; positioned inside border, grows left-to-right.
    // Width is updated each second by update_battery().
    bat_fill = lv_obj_create(bat_body);
    lv_obj_set_pos(bat_fill, 0, 0);
    lv_obj_set_size(bat_fill, 0, BAT_INNER_H);
    lv_obj_set_style_bg_color(bat_fill, bat_color(100), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bat_fill, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(bat_fill, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(bat_fill, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bat_fill, 0, LV_PART_MAIN);

    // Percentage label — drawn after fill so it renders on top. Sized
    // down to Montserrat 14 to fit inside the halved (16 px inner)
    // battery body without clipping the digits.
    bat_label = lv_label_create(bat_body);
    lv_obj_set_style_text_color(bat_label, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(bat_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_label_set_text(bat_label, "--");
    lv_obj_align(bat_label, LV_ALIGN_CENTER, 0, 0);

    // Terminal nub (positive terminal on the right)
    bat_nub = lv_obj_create(container);
    lv_obj_set_pos(bat_nub, BAT_W, (BAT_H - BAT_NUB_H) / 2);
    lv_obj_set_size(bat_nub, BAT_NUB_W, BAT_NUB_H);
    lv_obj_set_style_bg_color(bat_nub, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bat_nub, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(bat_nub, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(bat_nub, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bat_nub, 0, LV_PART_MAIN);
    clock_leaf.build(container,bat_body,bat_nub);
}

// 160×160 px analog clock. Hands are thin rectangles rotated around the
// clock center (80,80) using LVGL transform_rotation (tenths of degrees).
// build_analog_clock() creates the widget hidden; clock_screen_set_analog_face()
// toggles it and the digital time_label.
static void build_analog_clock(lv_obj_t *screen)
{
    analog_container = lv_obj_create(screen);
    lv_obj_set_size(analog_container, 320, 320);
    lv_obj_set_style_bg_opa(analog_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(analog_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(analog_container, 0, LV_PART_MAIN);
    lv_obj_clear_flag(analog_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(analog_container, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_align(analog_container, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(analog_container, LV_OBJ_FLAG_HIDDEN); // hidden until analog mode is on

    // Subtle clock face ring
    lv_obj_t *face = lv_obj_create(analog_container);
    lv_obj_set_pos(face, 1, 1);
    lv_obj_set_size(face, 316, 316);
    lv_obj_set_style_radius(face, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(face, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(face, lv_color_make(0x44, 0x44, 0x44), LV_PART_MAIN);
    lv_obj_set_style_border_width(face, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(face, 0, LV_PART_MAIN);
    lv_obj_clear_flag(face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(face, LV_OBJ_FLAG_CLICKABLE);

    // Hour hand: 4×60 px (tip=48, tail=12). Pivot at (2,48) → abs (80,80).
    hand_hour = lv_obj_create(analog_container);
    lv_obj_set_pos(hand_hour, 156, 64);   // 80-2=78, 80-48=32
    lv_obj_set_size(hand_hour, 8, 120);
    lv_obj_set_style_bg_color(hand_hour, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hand_hour, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hand_hour, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(hand_hour, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hand_hour, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(hand_hour, 4, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(hand_hour, 96, LV_PART_MAIN);
    lv_obj_clear_flag(hand_hour, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hand_hour, LV_OBJ_FLAG_CLICKABLE);

    // Minute hand: 4×88 px (tip=70, tail=18). Pivot at (2,70) → abs (80,80).
    hand_min = lv_obj_create(analog_container);
    lv_obj_set_pos(hand_min, 156, 20);    // 80-2=78, 80-70=10
    lv_obj_set_size(hand_min, 8, 176);
    lv_obj_set_style_bg_color(hand_min, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hand_min, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hand_min, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(hand_min, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hand_min, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(hand_min, 4, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(hand_min, 140, LV_PART_MAIN);
    lv_obj_clear_flag(hand_min, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hand_min, LV_OBJ_FLAG_CLICKABLE);

    // Second hand: 2×100 px (tip=78, tail=22). Pivot at (1,78) → abs (80,80). Red.
    hand_sec = lv_obj_create(analog_container);
    lv_obj_set_pos(hand_sec, 158, 4);     // 80-1=79, 80-78=2
    lv_obj_set_size(hand_sec, 4, 200);
    lv_obj_set_style_bg_color(hand_sec, lv_color_make(0xFF, 0x00, 0x00), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hand_sec, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hand_sec, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(hand_sec, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hand_sec, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(hand_sec, 2, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(hand_sec, 156, LV_PART_MAIN);
    lv_obj_clear_flag(hand_sec, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hand_sec, LV_OBJ_FLAG_CLICKABLE);

    // Center cap drawn last so it sits on top of all hands
    lv_obj_t *dot = lv_obj_create(analog_container);
    lv_obj_set_pos(dot, 154, 154);         // 80-3=77
    lv_obj_set_size(dot, 12, 12);
    lv_obj_set_style_bg_color(dot, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dot, 0, LV_PART_MAIN);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
}

static void update_analog_clock(const struct tm *t)
{
    // Angles in tenths of degrees, clockwise from 12 o'clock.
    // Hour:   30°/h  → 300 tenths/h,  + 0.5°/min  → 5 tenths/min
    // Minute:  6°/min → 60 tenths/min, + 0.1°/sec  → 1 tenth/sec
    // Second:  6°/sec → 60 tenths/sec
    int32_t h = (int32_t)(t->tm_hour % 12) * 300 + t->tm_min * 5;
    int32_t m = t->tm_min * 60 + t->tm_sec;
    int32_t s = t->tm_sec * 60;
    lv_obj_set_style_transform_rotation(hand_hour, h, LV_PART_MAIN);
    lv_obj_set_style_transform_rotation(hand_min,  m, LV_PART_MAIN);
    lv_obj_set_style_transform_rotation(hand_sec,  s, LV_PART_MAIN);
}

static void update_lora_indicator()
{
    // Green whenever the shared SX1262 rail is powered, including idle On.
    bool in_use = sx1262_powered();
    lv_color_t color = in_use
        ? lv_color_make(0x00, 0xFF, 0x80)
        : lv_color_make(0x33, 0x33, 0x33);
    lv_obj_set_style_arc_color(lora_arc,  color, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(lora_ball,  color, LV_PART_MAIN);
    lv_obj_set_style_bg_color(lora_stick, color, LV_PART_MAIN);
}

// Antenna icon: half-circle (∩) above a ball on a stick.
// All three parts are children of lora_container so realign_status_icons()
// can move the whole widget as one unit.
static void build_lora_indicator(lv_obj_t *screen)
{
    lora_container = lv_obj_create(screen);
    lv_obj_set_size(lora_container, 24, 36);
    lv_obj_set_style_bg_opa(lora_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(lora_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(lora_container, 0, LV_PART_MAIN);
    lv_obj_clear_flag(lora_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(lora_container, LV_ALIGN_TOP_RIGHT, -195, 54); // placeholder; realign() overrides

    // Stick: 2×12 px, centered at x=12, from y=24 down
    lora_stick = lv_obj_create(lora_container);
    lv_obj_set_pos(lora_stick, 11, 24);
    lv_obj_set_size(lora_stick, 2, 12);
    lv_obj_set_style_bg_color(lora_stick, lv_color_make(0x33,0x33,0x33), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(lora_stick, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(lora_stick, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(lora_stick, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(lora_stick, 0, LV_PART_MAIN);

    // Ball: 8×8 circle, center at (12, 20)
    lora_ball = lv_obj_create(lora_container);
    lv_obj_set_pos(lora_ball, 8, 16);
    lv_obj_set_size(lora_ball, 8, 8);
    lv_obj_set_style_bg_color(lora_ball, lv_color_make(0x33,0x33,0x33), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(lora_ball, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(lora_ball, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(lora_ball, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(lora_ball, 0, LV_PART_MAIN);

    // Arc: top half ∩, center at (12, 20), radius 11.
    // LVGL angles: 0°=east, 90°=south, 180°=west, 270°=north — clockwise.
    // 180°→360° traces west→north→east = top half ∩.
    lora_arc = lv_arc_create(lora_container);
    lv_obj_set_pos(lora_arc, 1, 9);
    lv_obj_set_size(lora_arc, 22, 22);
    lv_obj_set_style_bg_opa(lora_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(lora_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(lora_arc, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(lora_arc, 0, LV_PART_MAIN);
    lv_arc_set_angles(lora_arc, 180, 360);
    lv_arc_set_bg_angles(lora_arc, 0, 360);
    lv_obj_set_style_arc_color(lora_arc, lv_color_make(0x33,0x33,0x33), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(lora_arc, 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(lora_arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_clear_flag(lora_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lora_arc, LV_OBJ_FLAG_SCROLLABLE);
}

// Chains all status icons left of GPS, accommodating GPS label width changes
// (e.g. when satellite count is appended). Call after updating GPS label text
// and after lv_obj_update_layout(clock_screen).
static void realign_status_icons()
{
    lv_obj_update_layout(clock_screen);
    lv_obj_align_to(wardriver_container, gps_indicator,        LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    lv_obj_align_to(wifi_indicator,      wardriver_container, LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    lv_obj_align_to(bt_indicator,        wifi_indicator,      LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    lv_obj_align_to(sd_indicator,        bt_indicator,        LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    lv_obj_align_to(nfc_indicator,       sd_indicator,        LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    lv_obj_align_to(lora_container,      nfc_indicator,       LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
    if (mesh_top_count_label) {
        lv_obj_align_to(mesh_top_count_label, lora_container, LV_ALIGN_OUT_LEFT_MID, -WATCH_STATUS_GAP, 0);
        lv_obj_update_layout(clock_screen);
        // Large survey counters must not push the unread badge into the curve.
        lv_area_t badge;lv_obj_get_coords(mesh_top_count_label,&badge);
        if(badge.x1<36)lv_obj_align_to(mesh_top_count_label,lora_container,LV_ALIGN_OUT_BOTTOM_MID,0,2);
    }
}

static void update_bt_indicator()
{
    bool on = radio_control_powered(RadioKind::Bluetooth);
    lv_color_t color = on
        ? lv_color_make(0x00, 0xFF, 0x80)  // green — BT active
        : lv_color_make(0x33, 0x33, 0x33); // gray  — BT off
    lv_obj_set_style_text_color(bt_indicator, color, LV_PART_MAIN);
}

static void update_wifi_indicator()
{
    bool on = radio_control_powered(RadioKind::Wifi);
    bool panel = webpanel_is_running();
    lv_color_t color = panel
        ? lv_color_make(0x00, 0xD8, 0xFF)  // cyan — Panel session active
        : on ? lv_color_make(0x00, 0xFF, 0x80)
             : lv_color_make(0x33, 0x33, 0x33);
    lv_obj_set_style_text_color(wifi_indicator, color, LV_PART_MAIN);
    const char* label = panel ? LV_SYMBOL_WIFI " P" : LV_SYMBOL_WIFI;
    if (strcmp(lv_label_get_text(wifi_indicator), label)) {
        lv_label_set_text(wifi_indicator, label);
        realign_status_icons();
    }
}

// Tracks whether the SD was successfully mounted the last time we checked.
// Initialized in setup() to match the state after instance.begin().
static bool sd_was_ready = false;

// A single guarded mount attempt. Do not repeatedly power/mount a failed
// card; an explicit Retry from SD Manager is the only recovery admission.
static bool mount_sd_once(bool initial,bool retry=false,bool reopen=false){
    const auto before=i2c_bus_failures();
#ifndef TWATCH_SIMULATOR
    instance.io.pinMode(EXPANDS_SD_DET,INPUT);
#endif
    const bool inserted=instance.io.digitalRead(EXPANDS_SD_DET)==LOW;
    if(!inserted||i2c_bus_failures()!=before||
       !(reopen&&!retry?storage_recovery_start_remount():storage_recovery_start(StorageRisk::Mount,retry))){
        if(initial)storage_init(false);
        return false;
    }
    bool power_ok=true;
#ifndef TWATCH_SIMULATOR
    const auto power_before=i2c_bus_failures();
    // The guard must be durable before SD.end(), not only SD.begin().
    // Reopen only after host eject and raw I/O leases have drained.
    if(reopen){
        instance.uninstallSD();
        instance.powerControl(POWER_SD_CARD,false);
        delay(100);
    }
    instance.powerControl(POWER_SD_CARD,true);
    delay(100);
    power_ok=i2c_bus_failures()==power_before;
#else
    if(reopen)instance.uninstallSD();
#endif
    bool ok=power_ok&&instance.installSD();
    if(initial)storage_init(ok);
    else if(ok)storage_media_inserted();
    else storage_media_removed();
    if(!ok){instance.uninstallSD();
#ifndef TWATCH_SIMULATOR
        instance.powerControl(POWER_SD_CARD,false);
#endif
    }
    storage_recovery_finish(ok);
#ifndef TWATCH_SIMULATOR
    Serial.printf("[sd] guarded mount: %s\n",ok?"ready":storage_recovery_reason());
#endif
    return ok;
}

static void update_sd_indicator()
{
    static bool prev_usable = false;
    const bool prev_ready=sd_was_ready;
    usb_sd_service();
    if (!i2c_bus_ready(0x20)) return;
    const auto lifecycle=storage_stats().state;
    if(lifecycle==StorageState::Ejecting){
        if(storage_eject_ready()){
            if(storage_recovery_start(StorageRisk::Maintenance)){
                // Only the hardware mount owner may tear down the SDK filesystem.
                instance.uninstallSD();
#ifndef TWATCH_SIMULATOR
                const auto before=i2c_bus_failures();
                instance.powerControl(POWER_SD_CARD,false);
                const bool power_ok=i2c_bus_failures()==before;
#else
                const bool power_ok=true;
#endif
                sd_was_ready=false;
                // The filesystem is already detached even if power control fails.
                storage_eject_finish(true);
                storage_recovery_finish(true);
                if(!power_ok)crash_mark(CrashLane::Storage,"SD Manager","SD eject","SD power disable failed");
            }else storage_eject_finish(false);
        }
    }else if(lifecycle==StorageState::Ejected){
        // Deliberate eject is sticky for this boot. No automatic remount.
        if(storage_take_mount_request())
            sd_was_ready=mount_sd_once(false,storage_recovery_blocked(),false);
    }else if(storage_recovery_blocked()){
        // Quarantine is persisted across reboot, including a failed retry.
        // Never implicitly remount from a periodic status refresh.
        if(storage_idle()&&storage_recovery_take_retry())
            sd_was_ready=mount_sd_once(false,true,storage_needs_remount());
    }else if(sd_was_ready){
        const auto before=i2c_bus_failures();
        const bool removed=!storage_stats().media||instance.io.digitalRead(EXPANDS_SD_DET)==HIGH;
        if(i2c_bus_failures()!=before)return;
        if(removed){
            if(storage_stats().media){maps::invalidate_scope_index();}
            storage_media_removed();usb_sd_stop();wardriver_stop();mic_rec_stop();
            storage_release_image_cache();
            if(storage_idle()&&storage_recovery_start_remount()){
                instance.uninstallSD();
#ifndef TWATCH_SIMULATOR
                instance.powerControl(POWER_SD_CARD,false);
#endif
                sd_was_ready=false;storage_recovery_finish(true);
            }
        }else if(storage_needs_remount()&&storage_idle()){
            sd_was_ready=mount_sd_once(false,false,true);
        }
    }else if(!recovery_safe_mode()&&storage_idle()){
        sd_was_ready=mount_sd_once(false,false,storage_needs_remount());
    }
    lv_color_t color=storage_recovery_blocked()?lv_color_make(0xFF,0x66,0x33):
        sd_was_ready&&storage_stats().media?lv_color_make(0x00,0xFF,0x80):lv_color_make(0x33,0x33,0x33);
    lv_obj_set_style_text_color(sd_indicator,color,LV_PART_MAIN);
    const auto state=storage_stats();
    bool now_usable=state.accepting||(state.maintenance_busy&&state.media&&!state.usb_owned);
    if(now_usable!=prev_usable||sd_was_ready!=prev_ready)settings_screen_apply_sd_state();
    prev_usable=now_usable;
}

static void update_nfc_indicator()
{
    if (!i2c_bus_ready(0x34)) return;
    const auto before=i2c_bus_failures();
    bool on = instance.pmu.isEnableDLDO1();
    if (i2c_bus_failures()!=before) return;
    lv_color_t color = on
        ? lv_color_make(0x00, 0xFF, 0x80)
        : lv_color_make(0x33, 0x33, 0x33);
    lv_obj_set_style_image_recolor(nfc_indicator, color, LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(nfc_indicator, LV_OPA_COVER, LV_PART_MAIN);
}

static void update_battery()
{
    clock_leaf.refresh();
    int pct = status_cache_battery_percent();
    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;

    lv_color_t color = bat_color(pct);

    lv_obj_set_width(bat_fill, (int32_t)pct * BAT_INNER_W / 100);
    lv_obj_set_style_bg_color(bat_fill, color, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bat_nub, color, LV_PART_MAIN);

    char buf[16];
    if (status_cache_charging())
        snprintf(buf, sizeof(buf), "%d%% " LV_SYMBOL_CHARGE, pct);
    else
        snprintf(buf, sizeof(buf), "%d%%", pct);
    lv_label_set_text(bat_label, buf);
}

// Pack the alarm / stopwatch / timer indicators flush against the left
// edge of the battery widget, right-to-left in priority order. The
// rightmost slot is filled first, then the next slot inward, etc., so
// whichever subset is currently enabled always sits in a tidy row up
// against the battery instead of leaving gaps at fixed positions.
//
// Order from rightmost (closest to battery) outward:
//   alarm  → stopwatch  → timer
// Run from the 1 s clock tick and any time enabled state changes.
static void layout_battery_indicators()
{
    if (!alarm_indicator || !stopwatch_indicator || !timer_indicator) return;

    struct Entry { lv_obj_t *obj; bool on; };
    Entry order[] = {
        { alarm_indicator,     alarm_is_enabled()    },
        { stopwatch_indicator, stopwatch_is_running() },
        { timer_indicator,     timer_is_running()    },
    };

    // Keep all three indicators outside the centered battery and leaf.
    const int BAT_LEFT_OFFSET = -(BAT_W + BAT_NUB_W + battery_leaf::inset()) / 2;
    constexpr int GAP             = 8;
    constexpr int SLOT_W          = 26;
    // Match the battery's BOTTOM_MID offset (-10) so the indicator
    // row's bottom edge sits flush with the battery's bottom edge,
    // sharing a baseline at the very bottom of the visible disc.
    constexpr int Y_OFFSET        = -10;

    int filled = 0;
    for (auto &e : order) {
        if (e.on) {
            int cx = BAT_LEFT_OFFSET - GAP - SLOT_W / 2 - filled * SLOT_W;
            lv_obj_align(e.obj, LV_ALIGN_BOTTOM_MID, cx, Y_OFFSET);
            lv_obj_clear_flag(e.obj, LV_OBJ_FLAG_HIDDEN);
            filled++;
        } else {
            lv_obj_add_flag(e.obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

// Build a tiny 20×24 stopwatch/timer-style icon from primitives. The two
// variants share a green circular ring and an angled "hand"; the
// distinguishing feature is the cap on top — `wide_cap` true draws a wide
// flat knob (timer/kitchen-clock look) instead of the narrow stem of a
// stopwatch button. `hand_rotation_deci_deg` lets each variant point its
// hand a different direction so they read as two clearly distinct icons.
static lv_obj_t *build_clock_icon(lv_obj_t *parent, bool wide_cap,
                                  int16_t hand_rotation_deci_deg)
{
    static constexpr lv_color_t green = LV_COLOR_MAKE(0x00, 0xCC, 0x66);

    lv_obj_t *icon = lv_obj_create(parent);
    lv_obj_set_size(icon, 20, 24);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(icon, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(icon, 0, LV_PART_MAIN);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(icon, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    // Cap on top — stopwatch button (narrow) vs timer knob (wide flat).
    lv_obj_t *cap = lv_obj_create(icon);
    if (wide_cap) lv_obj_set_pos(cap, 3, 0), lv_obj_set_size(cap, 14, 4);
    else          lv_obj_set_pos(cap, 7, 0), lv_obj_set_size(cap,  6, 4);
    lv_obj_set_style_bg_color(cap, green, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(cap, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(cap, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(cap, 0, LV_PART_MAIN);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_SCROLLABLE);

    // The face — a green ring (transparent fill, 3 px green border).
    lv_obj_t *ring = lv_obj_create(icon);
    lv_obj_set_pos(ring, 0, 4);
    lv_obj_set_size(ring, 20, 20);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(ring, green, LV_PART_MAIN);
    lv_obj_set_style_border_width(ring, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(ring, 0, LV_PART_MAIN);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_SCROLLABLE);

    // Hand — a thin vertical rectangle pivoted at its bottom, rotated to
    // point in the direction the caller chose. Mounted inside the ring so
    // it gets clipped by the round face naturally if it ever goes long.
    lv_obj_t *hand = lv_obj_create(ring);
    lv_obj_set_pos(hand, 7, -2);   // bottom of hand sits at ring centre
    lv_obj_set_size(hand, 2, 9);
    lv_obj_set_style_bg_color(hand, green, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hand, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hand, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(hand, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hand, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(hand, 1, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(hand, 9, LV_PART_MAIN);
    lv_obj_set_style_transform_rotation(hand, hand_rotation_deci_deg, LV_PART_MAIN);
    lv_obj_clear_flag(hand, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hand, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
    return icon;
}

static void IRAM_ATTR on_back_btn_isr() { event_back_from_isr(); }

static void update_wardriver_indicator()
{
    bool running = wardriver_is_running();
    int  wc = running ? wardriver_get_wifi_count() : 0;
    int  bc = running ? wardriver_get_bt_count()   : 0;

    if (running) {
        lv_obj_set_style_text_color(wardriver_wifi_label,
            lv_color_make(0x00, 0xFF, 0x80), LV_PART_MAIN);
        if (wc > 999)
            lv_label_set_text(wardriver_wifi_label, LV_SYMBOL_EYE_OPEN " 999+");
        else if (wc > 0)
            lv_label_set_text_fmt(wardriver_wifi_label, LV_SYMBOL_EYE_OPEN " %d", wc);
        else
            lv_label_set_text(wardriver_wifi_label, LV_SYMBOL_EYE_OPEN);

        if (bc > 0) {
            if(bc>999)lv_label_set_text(wardriver_bt_label," 999+");
            else lv_label_set_text_fmt(wardriver_bt_label, " %d", bc);
            lv_obj_clear_flag(wardriver_bt_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(wardriver_bt_label, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_set_style_text_color(wardriver_wifi_label,
            lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
        lv_label_set_text(wardriver_wifi_label, LV_SYMBOL_EYE_OPEN);
        lv_obj_add_flag(wardriver_bt_label, LV_OBJ_FLAG_HIDDEN);
    }

    realign_status_icons();
}

static void on_clock_gesture(lv_event_t *e)
{
    if (pin_lock_active()) return;

    lv_indev_t *indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    edge_navigation_consume_gesture(e);
    if (dir == LV_DIR_LEFT) layout_open_home(HomeInput::SwipeLeft);
    else if (dir == LV_DIR_RIGHT) layout_open_home(HomeInput::SwipeRight);
    else if (dir == LV_DIR_TOP) layout_open_home(HomeInput::SwipeUp);
    else if (dir == LV_DIR_BOTTOM) layout_open_home(HomeInput::SwipeDown);
}

// Called by settings screen to switch between digital and analog face
void clock_screen_set_analog_face(bool analog)
{
    analog_face = analog;
    lv_obj_set_style_text_font(date_label, analog?&lv_font_montserrat_20:&lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_align(date_label, LV_ALIGN_CENTER, 0, analog ? 181 : 99);
    if (analog) {
        lv_obj_add_flag(time_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ampm_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(analog_container, LV_OBJ_FLAG_HIDDEN);
        // Circuit emblem and weather belong to the digital face — hide in analog.
        if (tech_logo)      lv_obj_add_flag(tech_logo,      LV_OBJ_FLAG_HIDDEN);
        if (weather_widget) lv_obj_add_flag(weather_widget, LV_OBJ_FLAG_HIDDEN);
        // Immediately drive hands to the current time
        struct tm t;
        status_cache_clock(&t);
        timezone_localize(&t);
        update_analog_clock(&t);
    } else {
        lv_obj_clear_flag(time_label, LV_OBJ_FLAG_HIDDEN);
        if(clock_12h&&clock_show_ampm)lv_obj_clear_flag(ampm_label,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(analog_container, LV_OBJ_FLAG_HIDDEN);
        if (tech_logo)      lv_obj_clear_flag(tech_logo,      LV_OBJ_FLAG_HIDDEN);
        if (weather_widget) lv_obj_clear_flag(weather_widget, LV_OBJ_FLAG_HIDDEN);
    }
}

// Called by the LoRa screen when LoRa power is toggled, for an immediate icon
// refresh. The actual state is read live in update_lora_indicator() (which also
// runs once a second), so the argument is no longer needed.
void clock_screen_set_lora_active(bool active)
{
    (void)active;
    update_lora_indicator();
}

// Positions AirTag, Flipper, Skimmer, EvilTwin, and Flock indicators relative
// to each other and the mesh envelope. From right to left: mesh, AirTag,
// Flipper, Skimmer, EvilTwin, Flock. Each indicator only takes a slot when
// it's visible, so when one is hidden the others slide right to fill in.
// Spacing: 65 px per slot; mesh occupies the rightmost position (x ~ 0).
static void update_scan_indicators()
{
    if (!airtag_indicator || !flock_indicator ||
        !flipper_indicator || !skimmer_indicator ||
        !evil_twin_indicator) return;

    bool airtag_vis   = airtag_get_count() > 0;
    // Flipper / Skimmer / EvilTwin indicators show only when at least one
    // detection has happened — they stay hidden while the wardriver /
    // detector is idle or running with zero hits.
    bool flipper_vis  = (flipper_get_count()   > 0);
    bool skimmer_vis  = (skimmer_get_count()   > 0);
    bool eviltwin_vis = (evil_twin_get_count() > 0);
    bool flock_vis    = (flock_get_count()     > 0);

    if (airtag_vis) {
        lv_obj_clear_flag(airtag_indicator, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(airtag_count_label, "%d", airtag_get_count());
    } else {
        lv_obj_add_flag(airtag_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    if (flipper_vis) {
        lv_obj_clear_flag(flipper_indicator, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(flipper_count_label, "%d", flipper_get_count());
    } else {
        lv_obj_add_flag(flipper_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    if (skimmer_vis) {
        lv_obj_clear_flag(skimmer_indicator, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(skimmer_count_label, "%d", skimmer_get_count());
    } else {
        lv_obj_add_flag(skimmer_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    if (eviltwin_vis) {
        lv_obj_clear_flag(evil_twin_indicator, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(evil_twin_count_label, "%d", evil_twin_get_count());
    } else {
        lv_obj_add_flag(evil_twin_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    if (flock_vis) {
        lv_obj_clear_flag(flock_indicator, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(flock_count_label, "%d", flock_get_count());
    } else {
        lv_obj_add_flag(flock_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    if (!airtag_vis && !flipper_vis && !skimmer_vis &&
        !eviltwin_vis && !flock_vis) return;

    // Row order, left -> right:
    //   flock | evil_twin | airtag | flipper | skimmer | (mesh)
    // Skimmer + Flipper sit to the right of AirTag; EvilTwin + Flock
    // stay on AirTag's left. Pack right-most slot first and step left
    // by 65 px per visible indicator so hidden ones collapse without
    // leaving a gap.
    int slot = 0;
    if (skimmer_vis) {
        lv_obj_align(skimmer_indicator, LV_ALIGN_BOTTOM_MID, slot, -60);
        slot -= 65;
    }
    if (flipper_vis) {
        lv_obj_align(flipper_indicator, LV_ALIGN_BOTTOM_MID, slot, -60);
        slot -= 65;
    }
    if (airtag_vis) {
        lv_obj_align(airtag_indicator, LV_ALIGN_BOTTOM_MID, slot, -60);
        slot -= 65;
    }
    if (eviltwin_vis) {
        lv_obj_align(evil_twin_indicator, LV_ALIGN_BOTTOM_MID, slot, -60);
        slot -= 65;
    }
    if (flock_vis) {
        lv_obj_align(flock_indicator, LV_ALIGN_BOTTOM_MID, slot, -60);
    }
}

// Called by meshtastic.cpp when a new message arrives or all are read
void clock_screen_set_mesh_count(int count)
{
    if (!mesh_top_count_label) return;
    if (count <= 0) {
        lv_obj_add_flag(mesh_top_count_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(mesh_top_count_label, LV_OBJ_FLAG_HIDDEN);
        if(count>99)lv_label_set_text(mesh_top_count_label,"99+");
        else lv_label_set_text_fmt(mesh_top_count_label, "%d", count);
        realign_status_icons();
    }
}

// Called by gps_screen when GPS power state changes
void clock_screen_set_gps_active(bool active)
{
    lv_color_t color = active
        ? lv_color_make(0x00, 0xFF, 0x80)
        : lv_color_make(0x33, 0x33, 0x33);
    lv_obj_set_style_text_color(gps_indicator, color, LV_PART_MAIN);
    if (!active) {
        lv_label_set_text(gps_indicator, LV_SYMBOL_GPS);
        realign_status_icons();
    }
}

static void update_clock(); // forward declaration

void clock_screen_set_12h(bool use_12h)
{
    clock_12h = use_12h;
    update_clock();   // refresh the displayed string + rescale the label
}

// True when the watch face shows time in 12-hour form — either the digital
// face has 12h enabled in settings, or the analog face is active (no implicit
// 24h cue on an analog dial). The alarm screen consults this to decide
// whether to show its AM/PM selector.
bool clock_screen_uses_12h()
{
    return clock_12h || analog_face;
}

void clock_screen_set_show_day(bool show)
{
    clock_show_day = show;
    update_clock();
}

void clock_screen_set_show_date(bool show)
{
    clock_show_date = show;
    update_clock();
}

void clock_screen_set_show_ampm(bool show)
{
    clock_show_ampm = show;
    update_clock();
}

void clock_screen_set_show_secs(bool show)
{
    clock_show_secs = show;
    update_clock();
}

void clock_screen_set_vibrate(bool enabled)
{
    clock_vibrate = enabled;
}

// Dim timer state — updated by settings screen callbacks
static uint32_t s_dim_timeout_ms   = 0;   // 0 = disabled
static uint8_t  s_dim_brightness   = DEVICE_MAX_BRIGHTNESS_LEVEL / 4;
static uint32_t s_last_activity_ms = 0;
static bool     s_is_dimmed        = false;

void clock_screen_set_dim_timeout(uint32_t ms)
{
    s_dim_timeout_ms = ms;
    // Reset activity timer and restore brightness when timeout changes
    s_last_activity_ms = millis();
    if (s_is_dimmed) {
        s_is_dimmed = false;
        instance.setBrightness(settings_get_brightness());
    }
}

void clock_screen_set_dim_brightness(uint8_t level)
{
    s_dim_brightness = level;
    // If already dimmed, apply new level immediately
    if (s_is_dimmed && !power_screen_off()) instance.setBrightness(s_dim_brightness);
}

static void dim_reset_activity()
{
    s_last_activity_ms = millis();
    if (s_is_dimmed && !power_screen_off()) {
        s_is_dimmed = false;
        instance.setBrightness(settings_get_brightness());
    }
}

void clock_motion_brighten(){
    dim_reset_activity();
}

static void motion_wake_poll(){
    if(motion_sample(millis(),power_screen_off()))power_motion_wake(millis());
}

// UTC RTC, local presentation handled by the Date & Time service.
void clock_screen_refresh(){update_clock();}
void clock_screen_get_local_time(struct tm *out){status_cache_clock(out);timezone_localize(out);}

// Called by gps_screen each second with the current satellite count
void clock_screen_set_sat_count(uint32_t count)
{
    if (count > 0)
        lv_label_set_text_fmt(gps_indicator, LV_SYMBOL_GPS " %lu", (unsigned long)count);
    else
        lv_label_set_text(gps_indicator, LV_SYMBOL_GPS);
    realign_status_icons();
}

// Skip bg_ticks for this many loop iterations after a screen transition
// is requested. Set by *_show() helpers; main loop drains this on each
// iteration. Gives LVGL guaranteed render budget when the wardriver +
// detector pipeline would otherwise stall the redraw.
static int s_lvgl_priority_cycles = 0;
void main_loop_request_lvgl_priority(int cycles) {
    if (cycles > s_lvgl_priority_cycles) s_lvgl_priority_cycles = cycles;
}

void clock_screen_show()
{
    layout_stack_reset();
    tool_launch_clear();
    // Refresh the pure watch-face widgets once when returning from a tool.
    // Hardware/status services continue independently of face rendering.
    update_clock();
    update_battery();
    layout_battery_indicators();
    update_lora_indicator();
    update_bt_indicator();
    update_wifi_indicator();
    update_scan_indicators();
    update_wardriver_indicator();
    lv_scr_load(clock_screen);
    lv_obj_invalidate(clock_screen);
    // Keep the complete invalidation, but service it on the normal LVGL
    // handler rather than rendering inside the input/navigation callback.
    if(auto* d=lv_display_get_default())
        if(auto* timer=lv_display_get_refr_timer(d))lv_timer_ready(timer);

    main_loop_request_lvgl_priority(12);
}

// Pad each side by this many px so the clock has breathing room from the
// screen edge.
#define CLOCK_TEXT_PAD_X     16
// Cap the up-scale so the rendered glyphs don't get too soft. The base
// font is now the custom 96 px Montserrat subset (digits / colon / AM /
// PM / space), so 1.5× = ~144 px tall is the practical visual ceiling
// before the time overlaps with the date label below.
#define CLOCK_TEXT_MAX_SCALE (LV_SCALE_NONE * 3 / 2)
// Allow the scaler to shrink down to 50 % so long formats ("00:00:00 PM"
// in 12 h mode) still fit on a 410-wide screen. Without this floor the
// "never shrink" guard would clip the seconds off the right edge.
#define CLOCK_TEXT_MIN_SCALE (LV_SCALE_NONE / 2)

// Defined in lv_font_montserrat_clock_96.c — bigger base font generated
// from the project's bundled Montserrat-Medium.ttf via tools/gen_clock_font.py.
// Only contains 14 glyphs (0-9, ':', ' ', 'A', 'M', 'P') so the flash
// cost is ~24 KB of glyph data instead of the ~120 KB a full-character
// 96 px font would cost.
extern "C" const lv_font_t lv_font_montserrat_clock_96;

// Resize the home-screen digital clock so the current format fills the
// width with `CLOCK_TEXT_PAD_X` of padding on each side. Called from
// update_clock() after the text is set; the scale only actually changes
// when (12h, show_ampm, show_secs) or the screen width change, so the
// expensive `lv_text_get_size` measurement is memoised against those
// inputs and skipped on the common per-second tick.
static void resize_clock_text()
{
    if (!time_label || !clock_screen) return;

    // Hash the inputs that affect the natural width. Per-second seconds
    // tick doesn't change this hash, so we early-out without remeasuring.
    int screen_w = lv_obj_get_width(clock_screen);
    // Digital face: keep the time smaller than full-width so the logo
    // above and the date/weather below have space.
    int usable_w = (screen_w - 2 * CLOCK_TEXT_PAD_X) * 74 / 100;
    if (usable_w <= 0) return;

    uint32_t key = ((uint32_t)usable_w << 3)
                 | (clock_12h        ? 0x4 : 0)
                 | (clock_show_ampm  ? 0x2 : 0)
                 | (clock_show_secs  ? 0x1 : 0);
    static uint32_t s_cached_key   = 0;
    if (key == s_cached_key) {
        // Same format + width as last call — scale and transform pivot
        // are still correct; the only thing that may have changed is the
        // label's text (its width can wiggle by a few px because '1' is
        // narrower than '8', but that's why we size off the worst-case
        // "00:00…" string, not the live text, so the pivot stays put).
        return;
    }
    s_cached_key = key;

    // Worst-case digit string for the current format ("00…" all wide
    // glyphs, plus the longest suffix). Sizing off the format rather than
    // the live string keeps the scale stable as the seconds tick —
    // Montserrat's "1" is narrower than "8", so a literal measurement
    // would jiggle slightly each second.
    // Retain the previous scale allowance for AM/PM, even though it is
    // now a separate label, so the existing digit size is unchanged.
    const char *ref;
    if (clock_12h) {
        if      (clock_show_secs && clock_show_ampm) ref = "00:00:00 PM";
        else if (clock_show_secs)                    ref = "00:00:00";
        else if (clock_show_ampm)                    ref = "00:00 PM";
        else                                         ref = "00:00";
    } else {
        ref = clock_show_secs ? "00:00:00" : "00:00";
    }

    lv_point_t sz;
    lv_text_get_size(&sz, ref, &lv_font_montserrat_clock_96, 0, 0,
                     LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int natural_w = sz.x;
    if (natural_w <= 0) return;

    int scale = (LV_SCALE_NONE * usable_w) / natural_w;
    if (scale < CLOCK_TEXT_MIN_SCALE) scale = CLOCK_TEXT_MIN_SCALE;
    if (scale > CLOCK_TEXT_MAX_SCALE) scale = CLOCK_TEXT_MAX_SCALE;
    // Increase the rendered digit height by approximately 8 px (two 4 px
    // font steps), while reserving the independent 24 px period label.
    scale += 8 * LV_SCALE_NONE / 96;
    lv_point_t digits_size{};
    lv_text_get_size(&digits_size,clock_show_secs?"00:00:00":"00:00",&lv_font_montserrat_clock_96,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    const int digit_budget=screen_w-2*CLOCK_TEXT_PAD_X-(clock_12h&&clock_show_ampm?2*(8+44):0);
    if(digits_size.x>0&&digit_budget>0){const int limit=LV_SCALE_NONE*digit_budget/digits_size.x;if(scale>limit)scale=limit;}
    if(scale>CLOCK_TEXT_MAX_SCALE)scale=CLOCK_TEXT_MAX_SCALE;
    clock_text_scale = scale;

    // Centre-pivot the transform so the visible centre doesn't drift —
    // the default pivot is the object's top-left and would push the time
    // off to the right when the scale changes.
    lv_obj_update_layout(time_label);
    int32_t lw = lv_obj_get_width(time_label);
    int32_t lh = lv_obj_get_height(time_label);
    lv_obj_set_style_transform_pivot_x(time_label, lw / 2, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(time_label, lh / 2, LV_PART_MAIN);
    lv_obj_set_style_transform_scale(time_label, scale, LV_PART_MAIN);
}

static void update_clock()
{
    struct tm t;
    status_cache_clock(&t); // RTC stores UTC

    timezone_localize(&t);

    if (analog_face) {
        update_analog_clock(&t);
    } else {
        char hours_buf[4];
        char rest_buf[16];
        if (clock_12h) {
            int h = t.tm_hour % 12;
            if (h == 0) h = 12;
            snprintf(hours_buf, sizeof(hours_buf), "%d", h);
            if (clock_show_secs)
                snprintf(rest_buf, sizeof(rest_buf), "%02d:%02d", t.tm_min, t.tm_sec);
            else
                snprintf(rest_buf, sizeof(rest_buf), "%02d", t.tm_min);
        } else {
            snprintf(hours_buf, sizeof(hours_buf), "%02d", t.tm_hour);
            if (clock_show_secs)
                snprintf(rest_buf, sizeof(rest_buf), "%02d:%02d", t.tm_min, t.tm_sec);
            else
                snprintf(rest_buf, sizeof(rest_buf), "%02d", t.tm_min);
        }
        lv_span_set_text(s_span_hours, hours_buf);
        lv_span_set_text(s_span_rest,  rest_buf);
        // Blink by toggling the colon span's color — the character stays in
        // the string so the total width never changes and the digits stay put.
        static bool s_colon_on = true;
        if (!clock_show_secs) s_colon_on = !s_colon_on;
        lv_style_set_text_color(&s_span_colon->style,
                                (clock_show_secs || s_colon_on) ? lv_color_white() : lv_color_black());
        lv_obj_invalidate(time_label);
        resize_clock_text();
        // Keep the digit group centred on the screen, not the combined
        // time and period. The independent smaller suffix follows its edge.
        if(clock_12h&&clock_show_ampm){
            const char* ap=t.tm_hour<12?"AM":"PM";
            if(strcmp(lv_label_get_text(ampm_label),ap))lv_label_set_text(ampm_label,ap);
            char digits[24];snprintf(digits,sizeof(digits),"%s:%s",hours_buf,rest_buf);
            lv_point_t size{};lv_text_get_size(&size,digits,&lv_font_montserrat_clock_96,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            const int right=(size.x*clock_text_scale)/(2*LV_SCALE_NONE);
            lv_obj_align(ampm_label,LV_ALIGN_CENTER,right+8+22,48);
            lv_obj_clear_flag(ampm_label,LV_OBJ_FLAG_HIDDEN);
        }else lv_obj_add_flag(ampm_label,LV_OBJ_FLAG_HIDDEN);
    }


    // Keep the last successful conditions and outlook visible during a
    // refresh. The third line shows reading age and actual GPS acquisition.
    if (weather_label) {
        char line[80], insight[64],age[32],reading[80],conditions[64];
        const auto w=weather_get();
        const char* state=weather_last_status_text();
        const char* gps=weather_gps_status_text();
        weather_format_conditions(w,conditions,sizeof(conditions));
        snprintf(line,sizeof(line),LV_SYMBOL_REFRESH " %s",conditions);
        const bool display_error=!w.valid&&strcmp(state,"OK")&&strcmp(state,"Cached")&&strcmp(state,"Tap to refresh")&&strcmp(state,"Forecast unavailable");
        if(display_error)
            snprintf(insight,sizeof(insight),"%s",state);
        else weather_format_insight(w,insight,sizeof(insight));
        weather_format_reading_age(w,age,sizeof(age));
        if(gps&&*gps)snprintf(reading,sizeof(reading),"%s | %s",gps,age);
        else snprintf(reading,sizeof(reading),"%s",age);
        // Only update changed labels; avoid invalidating the weather region
        // on every clock tick when neither age nor content has changed.
        lv_point_t text_size{};
        lv_text_get_size(&text_size,line,&lv_font_montserrat_16,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
        const lv_font_t* font=text_size.x>350?&lv_font_montserrat_14:&lv_font_montserrat_16;
        if(lv_obj_get_style_text_font(weather_label,LV_PART_MAIN)!=font)
            lv_obj_set_style_text_font(weather_label,font,LV_PART_MAIN);
        lv_text_get_size(&text_size,insight,&lv_font_montserrat_16,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
        const lv_font_t* outlook_font=text_size.x>350?&lv_font_montserrat_14:&lv_font_montserrat_16;
        if(outlook_font==&lv_font_montserrat_14){
            lv_text_get_size(&text_size,insight,outlook_font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            // Preserve entire meaningful groups on a narrow line instead
            // of clipping the timing marker. Error messages use ellipsis.
            for(size_t budget=40;!display_error&&text_size.x>350&&budget>=24;budget-=4){
                weather_format_insight(w,insight,budget);
                lv_text_get_size(&text_size,insight,outlook_font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            }
        }
        if(lv_obj_get_style_text_font(weather_insight,LV_PART_MAIN)!=outlook_font)
            lv_obj_set_style_text_font(weather_insight,outlook_font,LV_PART_MAIN);
        if(strcmp(lv_label_get_text(weather_label),line))lv_label_set_text(weather_label,line);
        if(strcmp(lv_label_get_text(weather_insight),insight))lv_label_set_text(weather_insight,insight);
        if(strcmp(lv_label_get_text(weather_reading),reading))lv_label_set_text(weather_reading,reading);
    }

    char date_buf[64];
    if (clock_show_day && clock_show_date)
        strftime(date_buf, sizeof(date_buf), "%A, %b %d, %Y", &t);
    else if (clock_show_day)
        strftime(date_buf, sizeof(date_buf), "%A", &t);
    else if (clock_show_date)
        strftime(date_buf, sizeof(date_buf), "%B %d, %Y", &t);
    else
        date_buf[0] = '\0';
    if (clock_show_day || clock_show_date) {
        lv_obj_clear_flag(date_label, LV_OBJ_FLAG_HIDDEN);
        if (strcmp(lv_label_get_text(date_label), date_buf) != 0)
            lv_label_set_text(date_label, date_buf);
    } else lv_obj_add_flag(date_label, LV_OBJ_FLAG_HIDDEN);
}

// Firmware name + version surfaced in the boot banner so support tickets carry
// a fixed anchor. Bump TWATCH_FW_VERSION in firmware_version.h on each cut.


// Shared firmware/simulator navigation actions. No GPIO or timing here.
static void navigation_forward_step(){
    if(gps_track_reminder_cancel())return;
    if(task_manager_cancel_confirmation())return;
    if(layout_stack_step(true))return;
    if(pin_challenge_back()||config_backup_screen_back()||idwallet_screen_back()||pin_settings_back()||usb_sd_screen_back()||sd_manager_screen_back()||encryption_screen_back()||vault_screen_back()||tool_folder_back())return;
    if(car_screen_back()||gps_navigation_history_back()||saved_places_back()||gps_tools_back()||map_screen_gps_back()||api_tools_screen_back()||wifi_audit_screen_back()||wifi_lan_screen_back()||wifi_diagnostics_screen_back()||wifi_arp_screen_back()||radio_analyze_screen_back())return;
    if(threat_radar_screen_is_active()){wardriver_screen_show();return;}
    if(wardriver_screen_is_active()){wardriver_screen_stop();tools_screen_show();return;}
    if(car_screen_is_active()||gps_navigation_screen_is_active()){gps_tools_return();return;}
    if (lv_screen_active() == clock_screen)
        layout_open_home(HomeInput::Power);
    else if (tool_shortcuts_step(true)||layout_radio_step(true)) return;
    else if (time_screen_from_clock()) clock_screen_show();
    else if (meshtastic_screen_is_active())
        nodes_screen_show();
    else if (nodes_screen_is_active())
        send_message_screen_show();
    else if (send_message_screen_is_active())
        configuration_screen_show();
    else if (configuration_screen_is_active()) {configuration_screen_commit();clock_screen_show();}
    else if (settings_screen_is_active() || quick_controls_screen_is_active())
        clock_screen_show();
}
static void navigation_back_normal(){
    if(gps_track_reminder_cancel())return;
    if(quick_controls_dismiss())return;
    if(task_manager_cancel_confirmation())return;
    if(onboarding_screen_is_active())return;
    if(settings_power_back())return;
    if(layout_stack_step(false))return;
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_handle_back())return;
#endif
    if(pin_challenge_back()||config_backup_screen_back()||idwallet_screen_back()||pin_settings_back()||usb_sd_screen_back()||sd_manager_screen_back()||encryption_screen_back()||vault_screen_back()||layout_manager_screen_back()||memory_details_screen_back())return;
    if(nfc_diagnostics_screen_back()||nfc_emulator_screen_back()||nfc_saved_screen_back()||date_time_screen_back()||recent_tools_back()||tools_manager_back()||tool_shortcuts_editor_back()||tool_shortcuts_step(false)||tool_folder_back())return;
    if(car_screen_back()||gps_navigation_history_back()||saved_places_back()||gps_tools_back()||map_screen_gps_back()||api_tools_screen_back()||wifi_audit_screen_back()||wifi_lan_screen_back()||wifi_diagnostics_screen_back()||wifi_arp_screen_back()||radio_analyze_screen_back())return;
    if(threat_radar_screen_is_active()){wardriver_screen_show();return;}
    if(wardriver_screen_is_active()){wardriver_screen_stop();tools_screen_show();return;}
    if(car_screen_is_active()||gps_navigation_screen_is_active()){gps_tools_return();return;}
    if (diagnostics_screen_back()) return;
    if (settings_screen_is_active()) {
        if(!tool_launch_return_to_origin())clock_screen_show();
    } else if (time_screen_is_active()) {
        time_screen_back();
    } else if (nfc_write_screen_is_active()) {
        nfc_write_screen_stop();
        if(!nfc_write_screen_return_saved())nfc_tools_return();
    } else if (nfc_tools_back()) {
        return;
    } else if (layout_radio_step(false)) {
        return;
    } else if (channels_screen_is_active()) {
        configuration_screen_show();
    } else if (configuration_screen_is_active()) {
        configuration_screen_commit();
        send_message_screen_show();
    } else if (send_message_screen_back()) {
        return;
    } else if (nodes_screen_is_active()) {
        meshtastic_screen_show();
    } else if (meshtastic_screen_is_active()) {
        if(tool_launch_from_tools())tools_screen_show();else clock_screen_show();
    } else if (scan_screen_is_active()) {
        scan_screen_stop();tools_screen_show();
    } else if (portscan_screen_is_active()) {
        portscan_stop();if(tool_policy_enabled("tool:wifi-audit/networks"))wifi_lan_screen_show();else tools_screen_show();
    } else if (camera_screen_is_active()) {
        camera_screen_stop();wifi_audit_return();
    } else if (evil_twin_screen_is_active()) {
        evil_twin_screen_stop();wifi_audit_return();
    } else if (deauther_screen_is_active()) {
        // Halt any in-progress deauth flood and tear the radio back down.
        deauther_screen_stop();
        wifi_audit_return();
    } else if (wpa3_sae_screen_is_active()) {
        // Stop the SAE Commit flood + free the mbedTLS state.
        wpa3_sae_screen_stop();
        wifi_audit_return();
    } else if (arp_mitm_screen_is_active()) {
        // Stop any poison loop, heal the ARP caches, restore the radio.
        arp_mitm_screen_stop();
        wifi_audit_return();
    } else if(ble_signature_screen_is_active()){
        ble_signature_screen_stop();ble_pair_screen_show();
    } else if(ble_spoof_screen_is_active()){
        ble_spoof_screen_stop();if(!tool_folder_return("BLE Spoof"))tools_screen_show();
    } else if (ble_pair_screen_is_active()) {
        // Detach the passive BLE scan consumer before leaving.
        ble_pair_screen_stop();
        if(!tool_folder_return("BLE Audit"))tools_screen_show();
    } else if (drone_screen_is_active()) {
        drone_screen_stop();
        if(!tool_folder_return("BLE Audit"))tools_screen_show();
    } else if (gatt_explorer_screen_back()) {
        return;
    } else if (rid_spoof_screen_is_active()) {
        rid_spoof_screen_stop();
        if(!tool_folder_return("BLE Spoof"))tools_screen_show();
    } else if (subghz_radio_screen_back() || lora_radio_screen_back()) {
        return;
    } else if (band_scanner_screen_is_active()) {
        band_scanner_screen_stop();
        subghz_radio_screen_show();
    } else if (mifare_screen_is_active()) {
        // Deactivate + power the NFC field down before leaving.
        mifare_screen_stop();
        if(!tool_folder_return("NFC"))tools_screen_show();
    } else if (badusb_screen_is_active()) {
        // Abort any in-progress keystroke injection before leaving.
        badusb_screen_stop();
        tools_screen_show();
    } else if (nfc_memory_screen_is_active()) {
        if(nfc_memory_screen_back())return;
        nfc_memory_screen_stop();
        nfc_tools_return();
    } else if(alarm_screen_is_active()||stopwatch_screen_is_active()||timer_screen_is_active()||calendar_screen_is_active()){
        if(tool_launch_direct_child("Time Tools")||tool_launch_home_root())tool_launch_return_to_origin();
        else if(tool_launch_time_child()||tool_launch_from_tools())time_screen_show();
        else clock_screen_show();
    } else if (lv_screen_active() == clock_screen) {
        layout_open_home(HomeInput::Back);
    } else if(tool_launch_from_tools()||tool_launch_home_root()){
        if(pager_screen_is_active())pager_stop();
        if(mouse_screen_is_active())mouse_hid_stop();
        tools_screen_show();
    } else {
        clock_screen_show();
    }
}
static void navigation_back_step(){
    navigation_back_normal();
}
static void navigation_return_home(){
    if(pin_lock_active()||onboarding_screen_is_active())return;
    gps_track_reminder_cancel();
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_request_home())return;
#endif
    quick_controls_dismiss();
    // Walk the normal exit paths so radio/tools cleanup and configuration
    // commits still run. An asynchronous add-on exit may need another tick.
    for(unsigned i=0;i<16&&lv_screen_active()!=clock_screen;++i){
#ifdef TWATCH_ADDON_SDK
        // An active add-on exits cooperatively; never spin on its worker.
        if(addon_sdk_request_home())return;
#endif
        navigation_back_normal();
    }
}

// Explicit short virtual controls never simulate a shutdown hold.
void panel_screen_button(char button){
    edge_navigation_cancel();
    power_note_activity(millis());dim_reset_activity();
    if(button=='h')navigation_return_home();
    else if(button=='b')navigation_back_step();
    else if(button=='p'){
        if(quick_controls_dismiss())return;
#ifdef TWATCH_ADDON_SDK
        if(addon_sdk_handle_back())return;
#endif
        if(onboarding_screen_is_active()||recent_tools_back()||tools_manager_back()||tool_shortcuts_editor_back()||layout_manager_screen_back())return;
        navigation_forward_step();
    }
}

// A global edge gesture uses the same cleanup paths as a long Back press.
static bool navigation_edge_action(EdgeAction action){
    if(quick_controls_screen_is_active()){
        if(action==EdgeAction::Home)quick_controls_dismiss();
        return true; // handled here; no retry or extra navigation
    }
    if(action==EdgeAction::QuickControls){
        if(lv_screen_active()==clock_screen)quick_controls_screen_show();
        else quick_controls_overlay_show([](){
            navigation_return_home();
            return lv_screen_active()==clock_screen;
        });
        return true;
    }
    navigation_return_home();
    return lv_screen_active()==clock_screen;
}



// Rescue is deliberately independent of the remainder of normal setup/loop.
// No SD, optional tool screens, radio services or watch settings are started here.
static bool rescue_boot=false;
static void show_startup_rescue(lv_obj_t* root){
    rescue_boot=true;
    lv_obj_clean(root);
    lv_obj_set_style_bg_color(root,lv_color_black(),0);
    lv_obj_set_style_border_width(root,0,0);
    lv_obj_set_style_pad_top(root,65,0);
    lv_obj_set_style_pad_hor(root,34,0);
    lv_obj_set_style_pad_row(root,16,0);
    lv_obj_set_flex_flow(root,LV_FLEX_FLOW_COLUMN);
    auto label=[&](const char* text,const lv_font_t* font){
        auto* l=lv_label_create(root);lv_obj_set_width(l,lv_pct(100));
        lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_font(l,font,0);
        lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,text);return l;
    };
    label("STARTUP RECOVERY",&lv_font_montserrat_20);
    label("Safe startup was interrupted. Automatic boot retries stopped.",&lv_font_montserrat_16);
    StartupTraceEntry boot{};
    if(startup_trace_read(0,boot)){
        char b[192];snprintf(b,sizeof(b),"Boot #%lu (%s)\n%s\n%s | entered at %lu ms",
            (unsigned long)boot.attempt,startup_mode_name(boot.mode),startup_stage_name(boot.stage),
            crash_reason_name(boot.reset_reason),(unsigned long)boot.at_ms);
        label(b,&lv_font_montserrat_16);
    }else{
        CrashReport r{};
        if(crash_history_read(0,r)){
            char b[128];snprintf(b,sizeof(b),"%s\nLast startup stage: %s",crash_reason_name(r.reason),r.ui.stage);
            // Only show fixed startup stage labels; do not expose protected tool data.
            if(!strcmp(r.ui.screen,"Startup"))label(b,&lv_font_montserrat_16);
            else label(crash_reason_name(r.reason),&lv_font_montserrat_16);
        }
    }
    if(!startup_trace_saved())label("Startup trace flash write/read failed.",&lv_font_montserrat_16);
    label("Settings and files are preserved.",&lv_font_montserrat_16);
    auto* status=label("",&lv_font_montserrat_16);
    auto* b=lv_button_create(root);lv_obj_set_size(b,lv_pct(100),52);
    auto* l=lv_label_create(b);lv_label_set_text(l,"Retry Safe Startup");lv_obj_center(l);
    lv_obj_add_event_cb(b,[](lv_event_t* e){
        if(recovery_retry_startup()){startup_trace_complete(millis());esp_restart();}
        else lv_label_set_text(static_cast<lv_obj_t*>(lv_event_get_user_data(e)),"Could not save recovery state.");
    },LV_EVENT_CLICKED,status);
    crash_mark(CrashLane::UI,"Diagnostics","Startup","Rescue screen");
    lv_refr_now(NULL);
}
void setup()
{
    startup_trace_begin(uint32_t(esp_reset_reason()),millis(),TWATCH_BUILD_ID);
    startup_trace_detail(StartupStage::CrashCapture,millis());
    crash_boot_capture();
    startup_trace_detail(StartupStage::Core,millis());
    crash_mark(CrashLane::UI,"Diagnostics","Startup","Core initialization");
    boot_recovery_begin();
    if(recovery_safe_mode())boot_recovery_flag()=true;
    startup_trace_mode(recovery_rescue_mode()?StartupMode::Rescue:recovery_safe_mode()?StartupMode::Safe:boot_recovery_active()?StartupMode::Recovery:StartupMode::Normal);
    boot_risk_capture();
    if(!recovery_rescue_mode()){
        storage_recovery_begin(boot_recovery_required(boot_cause()));
        encryption::init(); // Seed secure RNG before ADC/radio initialization.
        WiFi.persistent(false); // Do not store new station passwords in driver NVS.
        radio_manager_init();
        network_access_load();radio_control_load();
    }
    event_manager_init();
    ui_task_claim();
    i2c_bus_init();
    power_boot_gate();
    Serial.begin(115200);
    delay(50);   // let the USB-CDC link settle so the banner isn't truncated
    Serial.printf("\n%s firmware v%s  (T-Watch Ultra)  build %s %s\n",
                  TWATCH_FW_NAME, TWATCH_FW_VERSION, __DATE__, __TIME__);
    Serial.printf("Edition %s, source build %s\n", TWATCH_FW_EDITION, TWATCH_BUILD_ID);

    // Why did we just boot? Reboots are otherwise "silent" — this names the last
    // reset cause so a tester's crash tells us WHAT to chase (BROWNOUT = weak
    // battery / power sag during a radio TX; PANIC = a firmware fault, pair with
    // the esp32_exception_decoder backtrace above; TASK_WDT/INT_WDT = a loop
    // blocked too long). Free heap gives a baseline to spot a slow leak.
    {
        const char *why;
        switch (esp_reset_reason()) {
            case ESP_RST_POWERON:   why = "POWERON (cold boot)";        break;
            case ESP_RST_SW:        why = "SW (esp_restart)";           break;
            case ESP_RST_PANIC:     why = "PANIC (exception/abort)";    break;
            case ESP_RST_INT_WDT:   why = "INT_WDT (interrupt watchdog)"; break;
            case ESP_RST_TASK_WDT:  why = "TASK_WDT (loop stalled)";    break;
            case ESP_RST_WDT:       why = "WDT (other watchdog)";       break;
            case ESP_RST_BROWNOUT:  why = "BROWNOUT (voltage sag)";     break;
            case ESP_RST_DEEPSLEEP: why = "DEEPSLEEP wake";             break;
            case ESP_RST_EXT:       why = "EXT (external reset)";       break;
            default:                why = "UNKNOWN";                    break;
        }
        Serial.printf("[boot] reset reason: %s | free heap %u B | largest block %u B\n",
                      why, (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getMaxAllocHeap());
        Serial.printf("[boot] previous in-flight startup: %s\n",boot_risk_previous());
        StartupTraceEntry trace{};
        if(startup_trace_read(0,trace))Serial.printf("[startup] Interrupted #%lu %s | %s | %s | %lu ms | %s | build %s\n",
            (unsigned long)trace.attempt,startup_mode_name(trace.mode),startup_stage_name(trace.stage),
            crash_reason_name(trace.reset_reason),(unsigned long)trace.at_ms,trace.retained?"RTC":"flash",trace.build);
        if(!startup_trace_saved())Serial.println("[startup] Trace persistence incomplete");
    }

    startup_trace_mark(StartupStage::Board,millis());
    spi_bus_init();
    // The vendor MSC setup exposes/formats FFat; keep internal layout
    // private. The SD-only USB reader is initialized separately below.
    crash_stage(CrashLane::UI,"Board initialization");
    instance.begin(NO_INIT_FATFS | NO_HW_SD); // SD rail/mount owned by guarded mount below
    sx1262_power_boot_off();
    instance.powerControl(POWER_NFC, false); // ensure NFC is off on boot
    // GPS switch starts OFF; don't leave the boot-probed UART/rail powered.
    Serial1.end();
    instance.powerControl(POWER_GPS,false);
    instance.powerControl(POWER_SPEAK,false); // chime owns later amplifier power
    startup_trace_mark(StartupStage::Display,millis());
    crash_stage(CrashLane::UI,"Display initialization");
    beginLvglHelper(instance);
    qspi_display_init();

    // The default 10 px scroll threshold is tiny on the AMOLED: a tap with a
    // normal fingertip wobble gets read as a scroll, so the tile's CLICKED never
    // fires and screens (Cameras, Deauth, ...) won't open — worst on the lower
    // tiles you reach by scrolling. Raise it so a slightly-imperfect tap still
    // counts as a click while deliberate drags still scroll.
    for (lv_indev_t *id = lv_indev_get_next(NULL); id; id = lv_indev_get_next(id))
        if (lv_indev_get_type(id) == LV_INDEV_TYPE_POINTER)
            lv_indev_set_scroll_limit(id, 35);

    // Boot splash — technology/security emblem on black, with the
    // firmware name tucked at the bottom as a support anchor. Backlight on now so
    // it's visible; the splash stays up through the rest of setup (screen
    // construction) and is swapped for the clock below, held to a minimum time.
    instance.setBrightness(DEVICE_MAX_BRIGHTNESS_LEVEL);
    if(recovery_rescue_mode()){
        startup_trace_mark(StartupStage::Rescue,millis());
        auto* rescue=lv_obj_create(NULL);
        screen_owner_set(rescue,"Diagnostics","Startup");
        lv_scr_load(rescue);show_startup_rescue(rescue);return;
    }
    // Optional tool log loading cannot prevent the minimal rescue display.
    diaglog::init();
    const auto reset=esp_reset_reason();
    if(reset==ESP_RST_PANIC||reset==ESP_RST_INT_WDT||reset==ESP_RST_TASK_WDT||reset==ESP_RST_WDT||reset==ESP_RST_BROWNOUT||reset==ESP_RST_UNKNOWN)
        CALLISTO_LOG(ToolId::SystemDiagnostics, Fatal, AbnormalBoot);
    startup_trace_mark(StartupStage::Splash,millis());
    lv_obj_t *boot_splash = lv_obj_create(NULL);
    screen_owner_set(boot_splash,"Diagnostics","Startup");
    lv_obj_set_style_bg_color(boot_splash, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(boot_splash, 0, LV_PART_MAIN);
    lv_obj_t *boot_logo = tech_boot_art_create(boot_splash);
    lv_obj_align(boot_logo, LV_ALIGN_CENTER, 0, -24);   // nudged up to leave room for the name
    lv_obj_t *boot_brand = lv_label_create(boot_splash);
    lv_label_set_text(boot_brand, TWATCH_FW_NAME);
    lv_obj_set_style_text_color(boot_brand, lv_color_white(), LV_PART_MAIN);
    lv_obj_align(boot_brand, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_scr_load(boot_splash);
    lv_refr_now(NULL);                       // paint now; no timer handler in setup yet
    uint32_t boot_splash_ms = millis();
    startup_trace_mark(StartupStage::Sd,millis());
    crash_mark(CrashLane::UI,"Diagnostics","Startup","SD admission");

    // Register the USB Mass Storage interface and start the USB stack. Must run
    // after instance.begin() mounts the SD card; the card stays hidden from the
    // host until the USB SD screen mounts it.
    if(storage_recovery_blocked()||recovery_safe_mode()){
        storage_init(false);
        Serial.printf("[sd] recovery quarantine: %s\n",storage_recovery_reason());
    }else sd_was_ready=mount_sd_once(true);
    startup_trace_mark(StartupStage::Vault,millis());
    crash_stage(CrashLane::UI,"Vault / ID storage");
    vault::init();idwallet::init_storage();
    storage_bind_lvgl();record_mirror::bind_images();
    startup_trace_mark(StartupStage::Layout,millis());
    crash_stage(CrashLane::UI,"Tool policy / layout");
    tool_policy_load();
    layout_load();
    layout_remote_load();
    startup_trace_mark(StartupStage::Usb,millis());
    crash_stage(CrashLane::UI,"USB SD initialization");
    usb_sd_init();


    // Load the saved alarm-clock configuration from the SD card (if present).
    startup_trace_mark(StartupStage::AlarmWeather,millis());
    crash_stage(CrashLane::UI,"Alarm / weather settings");
    alarm_init();
    weather_init();     // restores last ambient reading from NVS (may be blank)

    // Build the clock screen
    startup_trace_mark(StartupStage::WatchFace,millis());
    crash_stage(CrashLane::UI,"Watch face construction");
    clock_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(clock_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(clock_screen, 0, LV_PART_MAIN);

    // GPS indicator — anchored to top-right; others chain off it via realign_status_icons()
    gps_indicator = lv_label_create(clock_screen);
    lv_obj_set_style_text_font(gps_indicator, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(gps_indicator, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_label_set_text(gps_indicator, LV_SYMBOL_GPS);
    lv_obj_align(gps_indicator, LV_ALIGN_TOP_RIGHT, -WATCH_GPS_RIGHT_INSET, WATCH_LOCK_TOP_INSET);

    // Wardriver indicator — flex container with green WiFi count and blue BT count
    wardriver_container = lv_obj_create(clock_screen);
    lv_obj_set_size(wardriver_container, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(wardriver_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(wardriver_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(wardriver_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(wardriver_container, 2, LV_PART_MAIN);
    lv_obj_clear_flag(wardriver_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(wardriver_container, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(wardriver_container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wardriver_container,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    wardriver_wifi_label = lv_label_create(wardriver_container);
    lv_obj_set_style_text_font(wardriver_wifi_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(wardriver_wifi_label, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_label_set_text(wardriver_wifi_label, LV_SYMBOL_EYE_OPEN);

    wardriver_bt_label = lv_label_create(wardriver_container);
    lv_obj_set_style_text_font(wardriver_bt_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(wardriver_bt_label, lv_color_make(0x55, 0x99, 0xFF), LV_PART_MAIN);
    lv_label_set_text(wardriver_bt_label, "");
    lv_obj_add_flag(wardriver_bt_label, LV_OBJ_FLAG_HIDDEN);

    // WiFi indicator
    wifi_indicator = lv_label_create(clock_screen);
    lv_obj_set_style_text_font(wifi_indicator, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(wifi_indicator, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_label_set_text(wifi_indicator, LV_SYMBOL_WIFI);

    // Bluetooth indicator
    bt_indicator = lv_label_create(clock_screen);
    lv_obj_set_style_text_font(bt_indicator, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(bt_indicator, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_label_set_text(bt_indicator, LV_SYMBOL_BLUETOOTH);

    // SD card indicator
    sd_indicator = lv_label_create(clock_screen);
    lv_obj_set_style_text_font(sd_indicator, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(sd_indicator, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_label_set_text(sd_indicator, LV_SYMBOL_SD_CARD);

    // NFC indicator (between SD and LoRa) — arc logo image, recolored for on/off state
    nfc_indicator = lv_image_create(clock_screen);
    lv_image_set_src(nfc_indicator, &nfc_icon_dsc);
    lv_obj_set_style_image_recolor(nfc_indicator, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(nfc_indicator, LV_OPA_COVER, LV_PART_MAIN);

    // LoRa antenna indicator (leftmost) — composite widget built separately
    build_lora_indicator(clock_screen);

    // Unread-Meshtastic-message badge, sits to the immediate left of the
    // LoRa icon. White count on a red pill, hidden when count == 0.
    mesh_top_count_label = lv_label_create(clock_screen);
    lv_obj_set_style_text_color(mesh_top_count_label, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(mesh_top_count_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_bg_color(mesh_top_count_label, lv_color_make(0xC0, 0x20, 0x20), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(mesh_top_count_label, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(mesh_top_count_label, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(mesh_top_count_label, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(mesh_top_count_label, 1, LV_PART_MAIN);
    lv_label_set_text(mesh_top_count_label, "0");
    lv_obj_add_flag(mesh_top_count_label, LV_OBJ_FLAG_HIDDEN);

    // Spangroup so the blinking colon can change color without changing
    // the string width — keeping hours and minutes pixel-stable.
    time_label = lv_spangroup_create(clock_screen);
    lv_obj_set_style_text_font(time_label, &lv_font_montserrat_clock_96, LV_PART_MAIN);
    lv_obj_set_style_text_color(time_label, lv_color_white(), LV_PART_MAIN);
    lv_spangroup_set_align(time_label, LV_TEXT_ALIGN_CENTER);
    lv_spangroup_set_mode(time_label, LV_SPAN_MODE_FIXED);
    lv_obj_set_width(time_label, lv_pct(100));
    lv_obj_align(time_label, LV_ALIGN_CENTER, 0, 40);   // keep clear of the circuit emblem

    s_span_hours = lv_spangroup_new_span(time_label);
    lv_span_set_text(s_span_hours, "00");

    s_span_colon = lv_spangroup_new_span(time_label);
    lv_span_set_text(s_span_colon, ":");

    s_span_rest = lv_spangroup_new_span(time_label);
    lv_span_set_text(s_span_rest, "00");

    ampm_label=lv_label_create(clock_screen);
    lv_obj_set_width(ampm_label,44);
    lv_obj_set_style_text_align(ampm_label,LV_TEXT_ALIGN_CENTER,LV_PART_MAIN);
    lv_obj_set_style_text_font(ampm_label,&lv_font_montserrat_24,LV_PART_MAIN);
    lv_obj_set_style_text_color(ampm_label,lv_color_white(),LV_PART_MAIN);
    lv_label_set_text(ampm_label,"AM");
    lv_obj_clear_flag(ampm_label,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ampm_label,LV_OBJ_FLAG_HIDDEN);

    date_label = lv_label_create(clock_screen);
    lv_obj_set_style_text_color(date_label, lv_color_make(0xAA, 0xAA, 0xAA), LV_PART_MAIN);
    lv_obj_set_style_text_font(date_label, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_set_style_text_align(date_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(date_label, "");
    lv_obj_align(date_label, LV_ALIGN_CENTER, 0, 99);
    // Visibility is driven by Show Day / Show Date in update_clock().

    // Original circuit emblem below the status icons, above the big time.
    tech_logo = tech_clock_art_create(clock_screen);
    lv_obj_align(tech_logo, LV_ALIGN_TOP_MID, 0, 48);   // below the status-icon row
    lv_obj_clear_flag(tech_logo, LV_OBJ_FLAG_CLICKABLE);

    // A transparent hit region covers all three compact weather lines. The labels
    // themselves remain small; an ordinary tap refreshes, a swipe navigates.
    weather_widget=lv_obj_create(clock_screen);
    lv_obj_remove_style_all(weather_widget);
    lv_obj_set_size(weather_widget,350,76);
    lv_obj_align(weather_widget,LV_ALIGN_CENTER,0,157);
    lv_obj_clear_flag(weather_widget,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(weather_widget,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(weather_widget,LV_OBJ_FLAG_GESTURE_BUBBLE);
    weather_label=lv_label_create(weather_widget);
    lv_obj_set_width(weather_label,350);
    lv_obj_set_style_text_font(weather_label,&lv_font_montserrat_16,LV_PART_MAIN);
    lv_obj_set_style_text_color(weather_label,lv_color_make(0x00,0xE8,0xFF),LV_PART_MAIN);
    lv_obj_set_style_text_align(weather_label,LV_TEXT_ALIGN_CENTER,LV_PART_MAIN);
    lv_label_set_long_mode(weather_label,LV_LABEL_LONG_CLIP);
    lv_label_set_text(weather_label,LV_SYMBOL_REFRESH "  weather -");
    lv_obj_align(weather_label,LV_ALIGN_TOP_MID,0,3);
    lv_obj_clear_flag(weather_label,LV_OBJ_FLAG_CLICKABLE);
    weather_insight=lv_label_create(weather_widget);
    lv_obj_set_width(weather_insight,350);
    lv_obj_set_style_text_font(weather_insight,&lv_font_montserrat_16,LV_PART_MAIN);
    lv_obj_set_style_text_color(weather_insight,lv_color_make(0xBC,0xD1,0xD6),LV_PART_MAIN);
    lv_obj_set_style_text_align(weather_insight,LV_TEXT_ALIGN_CENTER,LV_PART_MAIN);
    lv_label_set_long_mode(weather_insight,LV_LABEL_LONG_DOT);
    lv_label_set_text(weather_insight,"Tap to refresh");
    lv_obj_align(weather_insight,LV_ALIGN_TOP_MID,0,27);
    lv_obj_clear_flag(weather_insight,LV_OBJ_FLAG_CLICKABLE);
    weather_reading=lv_label_create(weather_widget);
    lv_obj_set_width(weather_reading,350);
    lv_obj_set_style_text_font(weather_reading,&lv_font_montserrat_14,LV_PART_MAIN);
    lv_obj_set_style_text_color(weather_reading,lv_color_make(0x9B,0xAA,0xB8),LV_PART_MAIN);
    lv_obj_set_style_text_align(weather_reading,LV_TEXT_ALIGN_CENTER,LV_PART_MAIN);
    lv_label_set_long_mode(weather_reading,LV_LABEL_LONG_CLIP);
    lv_label_set_text(weather_reading,"Read: --");
    lv_obj_align(weather_reading,LV_ALIGN_TOP_MID,0,49);
    lv_obj_clear_flag(weather_reading,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(weather_widget,[](lv_event_t* e){
        static lv_point_t origin{};
        static bool moved=false;
        auto code=lv_event_get_code(e);
        if(code==LV_EVENT_PRESSED){moved=false;if(auto* indev=lv_event_get_indev(e))lv_indev_get_point(indev,&origin);}
        else if(code==LV_EVENT_PRESSING){if(auto* indev=lv_event_get_indev(e)){lv_point_t p;lv_indev_get_point(indev,&p);if(abs(p.x-origin.x)>12||abs(p.y-origin.y)>12)moved=true;}}
        else if(code==LV_EVENT_GESTURE||code==LV_EVENT_PRESS_LOST)moved=true;
        else if(code==LV_EVENT_SHORT_CLICKED&&!moved&&!pin_lock_active()){
            weather_fetch_async();
        }
    },LV_EVENT_ALL,nullptr);

    build_battery_widget(clock_screen);

    // Alarm-enabled indicator — bell glyph positioned to the left of the
    // battery widget, vertically centred with it. Hidden by default; shown
    // when the alarm module reports the alarm enabled.
    alarm_indicator = lv_label_create(clock_screen);
    lv_obj_set_style_text_font(alarm_indicator, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(alarm_indicator, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_label_set_text(alarm_indicator, LV_SYMBOL_BELL);
    lv_obj_align(alarm_indicator, LV_ALIGN_BOTTOM_MID, -95, -10);
    lv_obj_add_flag(alarm_indicator, LV_OBJ_FLAG_HIDDEN);

    // Timer + stopwatch indicators — sit further left of the alarm bell.
    // Each is a small custom ring icon; only shown while their respective
    // module reports actively running. The two icons differ in cap shape
    // (wide knob vs narrow stem) and hand angle so they're distinguishable
    // at a glance even at 20 px wide.
    stopwatch_indicator = build_clock_icon(clock_screen,
                                           /*wide_cap=*/false,
                                           /*hand_rotation_deci_deg=*/450);   // 1:30
    lv_obj_align(stopwatch_indicator, LV_ALIGN_BOTTOM_MID, -125, -10);

    timer_indicator     = build_clock_icon(clock_screen,
                                           /*wide_cap=*/true,
                                           /*hand_rotation_deci_deg=*/-450);  // 10:30
    lv_obj_align(timer_indicator,     LV_ALIGN_BOTTOM_MID, -158, -10);
    build_analog_clock(clock_screen);

    // AirTag scanner indicator — flex row of disc-icon + count. Hidden until
    // Find My observations from Scanner / Wardriver position it left of the
    // mesh icon when both are visible, or centered when only this one is.
    airtag_indicator = lv_obj_create(clock_screen);
    lv_obj_set_size(airtag_indicator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(airtag_indicator, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(airtag_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(airtag_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(airtag_indicator, 4, LV_PART_MAIN);
    lv_obj_clear_flag(airtag_indicator, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(airtag_indicator, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(airtag_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(airtag_indicator,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(airtag_indicator, LV_OBJ_FLAG_HIDDEN);

    // Disc body
    lv_obj_t *airtag_disc = lv_obj_create(airtag_indicator);
    lv_obj_set_size(airtag_disc, 22, 22);
    lv_obj_set_style_radius(airtag_disc, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(airtag_disc, lv_color_make(0xEE, 0xEE, 0xEE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(airtag_disc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(airtag_disc, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(airtag_disc, 0, LV_PART_MAIN);
    lv_obj_clear_flag(airtag_disc, LV_OBJ_FLAG_SCROLLABLE);

    // Inner dot inside the disc (AirTag's Apple-logo placement)
    lv_obj_t *airtag_dot = lv_obj_create(airtag_disc);
    lv_obj_set_size(airtag_dot, 6, 6);
    lv_obj_set_style_radius(airtag_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(airtag_dot, lv_color_make(0x99, 0x99, 0x99), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(airtag_dot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(airtag_dot, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(airtag_dot, 0, LV_PART_MAIN);
    lv_obj_clear_flag(airtag_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(airtag_dot);

    // Discovery count
    airtag_count_label = lv_label_create(airtag_indicator);
    lv_obj_set_style_text_font(airtag_count_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(airtag_count_label, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(airtag_count_label, "0");

    // Flipper Zero indicator — tiny cyan dolphin-pill + count. Same layout
    // pattern as the AirTag indicator next to it. Hidden until first
    // detection; update_scan_indicators() positions it left of AirTag.
    flipper_indicator = lv_obj_create(clock_screen);
    lv_obj_set_size(flipper_indicator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(flipper_indicator, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(flipper_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(flipper_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(flipper_indicator, 4, LV_PART_MAIN);
    lv_obj_clear_flag(flipper_indicator, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(flipper_indicator, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(flipper_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(flipper_indicator,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(flipper_indicator, LV_OBJ_FLAG_HIDDEN);

    // Orange dolphin-pill — at this size it reads as a small dolphin silhouette.
    lv_obj_t *flipper_body = lv_obj_create(flipper_indicator);
    lv_obj_set_size(flipper_body, 26, 14);
    lv_obj_set_style_radius(flipper_body, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(flipper_body, lv_color_make(0xFF, 0x88, 0x00), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(flipper_body, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(flipper_body, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(flipper_body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(flipper_body, LV_OBJ_FLAG_SCROLLABLE);

    // Tiny dark eye, anchored inside the pill near the "front"
    lv_obj_t *flipper_eye = lv_obj_create(flipper_body);
    lv_obj_set_size(flipper_eye, 3, 3);
    lv_obj_set_style_radius(flipper_eye, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(flipper_eye, lv_color_make(0x11, 0x11, 0x11), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(flipper_eye, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(flipper_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(flipper_eye, 0, LV_PART_MAIN);
    lv_obj_clear_flag(flipper_eye, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(flipper_eye, LV_ALIGN_LEFT_MID, 4, -1);

    flipper_count_label = lv_label_create(flipper_indicator);
    lv_obj_set_style_text_font(flipper_count_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(flipper_count_label, lv_color_make(0xFF, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(flipper_count_label, "0");

    // Skimmer indicator — red "SK" badge + count. Hidden until the
    // wardriver / standalone scanner flags an HC-0x device. Sits between
    // the Flipper indicator and the EvilTwin indicator.
    skimmer_indicator = lv_obj_create(clock_screen);
    lv_obj_set_size(skimmer_indicator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(skimmer_indicator, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(skimmer_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(skimmer_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(skimmer_indicator, 4, LV_PART_MAIN);
    lv_obj_clear_flag(skimmer_indicator, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(skimmer_indicator, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(skimmer_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(skimmer_indicator,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(skimmer_indicator, LV_OBJ_FLAG_HIDDEN);

    // Red badge with "SK" letters — reads as "skimmer alert" at indicator scale.
    lv_obj_t *sk_badge = lv_obj_create(skimmer_indicator);
    lv_obj_set_size(sk_badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(sk_badge, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sk_badge, lv_color_make(0xCC, 0x22, 0x22), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sk_badge, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sk_badge, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(sk_badge, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(sk_badge, 1, LV_PART_MAIN);
    lv_obj_clear_flag(sk_badge, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *sk_lbl = lv_label_create(sk_badge);
    lv_obj_set_style_text_font(sk_lbl, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(sk_lbl, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(sk_lbl, "SK");

    skimmer_count_label = lv_label_create(skimmer_indicator);
    lv_obj_set_style_text_font(skimmer_count_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(skimmer_count_label, lv_color_make(0xFF, 0x66, 0x66), LV_PART_MAIN);
    lv_label_set_text(skimmer_count_label, "0");

    // Evil-twin indicator — "ET" tag in alert orange + count. Hidden until
    // the wardriver flags at least one same-SSID/different-auth conflict;
    // sits between the Skimmer indicator and the Flock indicator in the
    // home-screen status row.
    evil_twin_indicator = lv_obj_create(clock_screen);
    lv_obj_set_size(evil_twin_indicator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(evil_twin_indicator, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(evil_twin_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(evil_twin_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(evil_twin_indicator, 4, LV_PART_MAIN);
    lv_obj_clear_flag(evil_twin_indicator, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(evil_twin_indicator, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(evil_twin_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(evil_twin_indicator,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(evil_twin_indicator, LV_OBJ_FLAG_HIDDEN);

    // "ET" badge — small orange pill with white letters reads as
    // "evil twin alert" at the indicator's tiny size.
    lv_obj_t *et_badge = lv_obj_create(evil_twin_indicator);
    lv_obj_set_size(et_badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(et_badge, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(et_badge, lv_color_make(0xFF, 0x66, 0x00), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(et_badge, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(et_badge, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(et_badge, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(et_badge, 1, LV_PART_MAIN);
    lv_obj_clear_flag(et_badge, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *et_lbl = lv_label_create(et_badge);
    lv_obj_set_style_text_font(et_lbl, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(et_lbl, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(et_lbl, "ET");

    evil_twin_count_label = lv_label_create(evil_twin_indicator);
    lv_obj_set_style_text_font(evil_twin_count_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(evil_twin_count_label, lv_color_make(0xFF, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(evil_twin_count_label, "0");

    // Flock/OUI indicator — warning icon + count, hidden until first detection.
    // Shown to the LEFT of the AirTag indicator.
    flock_indicator = lv_obj_create(clock_screen);
    lv_obj_set_size(flock_indicator, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(flock_indicator, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(flock_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(flock_indicator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(flock_indicator, 4, LV_PART_MAIN);
    lv_obj_clear_flag(flock_indicator, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(flock_indicator, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(flock_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(flock_indicator,
        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(flock_indicator, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *flock_icon = lv_label_create(flock_indicator);
    lv_obj_set_style_text_font(flock_icon, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(flock_icon, lv_color_make(0xFF, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(flock_icon, LV_SYMBOL_WARNING);

    flock_count_label = lv_label_create(flock_indicator);
    lv_obj_set_style_text_font(flock_count_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(flock_count_label, lv_color_make(0xFF, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(flock_count_label, "0");

    // Boot only navigation/service-coupled screens. Independent tools construct on first open.
    startup_trace_mark(StartupStage::RadioScreens,millis());
    pin_lock_init(clock_screen);
    gps_screen_create();
    crash_stage(CrashLane::UI,"Radio and navigation screens");
    lora_screen_create();
    nfc_screen_create();
    meshtastic_screen_create();
    send_message_screen_create();
    // Maps is constructed only on explicit launch (including normal boot).
    configuration_screen_create();
    startup_trace_mark(StartupStage::ToolLauncher,millis());
    crash_stage(CrashLane::UI,"Settings and tool launcher");
    settings_screen_create();
    layout_manager_screen_create();
    tools_screen_create();
    wifi_screen_create();
    wifi_radio_screen_create();
    bluetooth_screen_create();
    lora_radio_screen_create();
    subghz_radio_screen_create();
    startup_trace_mark(StartupStage::OptionalScreens,millis());
    crash_stage(CrashLane::UI,"Optional tool screens");
    deauther_screen_create();
    arp_mitm_screen_create();
    ble_pair_screen_create();
    ble_signature_screen_create();
    ble_spoof_screen_create();
    drone_screen_create();
    gatt_explorer_screen_create();
    rid_spoof_screen_create();
    badusb_screen_create();
    onboarding_init();
    onboarding_screen_create();
    stopwatch_screen_create();
    timer_screen_create();
    alarm_screen_create();
    quick_controls_screen_create();
    wardriver_screen_create();
    lv_obj_add_event_cb(clock_screen, on_clock_gesture, LV_EVENT_GESTURE, NULL);
    // Hold the boot splash to a minimum ~1.5 s, then reveal the clock.
    startup_trace_mark(StartupStage::RevealHome,millis());
    while (millis() - boot_splash_ms < 1500) delay(10);
    // First boot after a flash: show the one-time authorized-use disclaimer
    // instead of the clock; it advances to the clock once accepted.
    if (onboarding_needed()) onboarding_screen_show();
    else                     lv_scr_load(clock_screen);
    lv_obj_del(boot_splash);
    startup_trace_mark(StartupStage::PowerInput,millis());
    crash_mark(CrashLane::UI,"Diagnostics","Startup","Power and input initialization");
    s_last_activity_ms = millis();

    power_init();
    startup_trace_detail(StartupStage::PowerEdgeNavigation,millis());crash_stage(CrashLane::UI,"Input: edge navigation");
    edge_navigation_install(clock_screen,navigation_edge_action);

    // Power button short press cycles forward through screens:
    //   - clock -> WiFi -> GPS -> LoRa -> Bluetooth -> NFC
    //   - NFC -> clock; swipe-RIGHT advances, swipe-LEFT goes back.
    //   - meshtastic -> nodes -> send_message -> map (when tiles exist)
    //     -> configuration -> clock (same chain as swipe-RIGHT)
    //   - favorite pages -> Time -> clock (swipe-LEFT chain)
    //   - settings -> clock
    startup_trace_detail(StartupStage::PowerPmuEvent,millis());crash_stage(CrashLane::UI,"Input: PMU callback");
    instance.onEvent([](DeviceEvent_t event, void *params, void *user_data) {
        const auto type = instance.getPMUEventType(params);
        if (type == PMU_EVENT_USBC_INSERT || type == PMU_EVENT_USBC_REMOVE)
            power_usb_connection_changed(type == PMU_EVENT_USBC_INSERT);
        if (type == PMU_EVENT_KEY_DOWN) {
            panel_screen_physical_input();
            edge_navigation_cancel();
            power_button_down(millis());
            if (!power_screen_off()) dim_reset_activity();
        }
        if (type == PMU_EVENT_KEY_UP) power_button_up(millis());
        if (type == PMU_EVENT_KEY_CLICKED && power_allow_click()) {
            power_note_activity(millis());
            dim_reset_activity();
            if (clock_vibrate) instance.vibrator();
            if(quick_controls_dismiss())return;
#ifdef TWATCH_ADDON_SDK
            if (addon_sdk_handle_back()) return;
#endif
            if (onboarding_screen_is_active()||recent_tools_back()||tools_manager_back()||tool_shortcuts_editor_back()||layout_manager_screen_back()) return;
            navigation_forward_step();
        }
    }, POWER_EVENT, NULL);
    startup_trace_detail(StartupStage::PowerSensorEvent,millis());crash_stage(CrashLane::UI,"Input: sensor callback");
    instance.onEvent([](DeviceEvent_t, void*, void*){
        motion_irq_serviced();
    }, SENSOR_EVENT, NULL);

    // Back button (GPIO0): GPS → clock
    startup_trace_detail(StartupStage::PowerBackIrq,millis());crash_stage(CrashLane::UI,"Input: Back GPIO interrupt");
    pinMode(0, INPUT_PULLUP);
    attachInterrupt(0, on_back_btn_isr, FALLING);

    // sd_was_ready is tracked solely by the guarded mount lifecycle.
    // Pull persisted meshtastic channel state off the SD card now
    // that it's mounted. Safe before LoRa is enabled - channels are
    // just data; meshtastic_set_active() reads from s_channels when
    // it starts transmitting.
    startup_trace_mark(StartupStage::SavedStatus,millis());
    crash_stage(CrashLane::UI,"Saved channels and status");
    meshtastic_load_channels_from_sd();
    realign_status_icons();
    layout_battery_indicators(); // seed packing so a boot-enabled alarm renders immediately
    update_clock();
    update_battery();
    update_lora_indicator();
    update_bt_indicator();
    update_wifi_indicator();
    update_sd_indicator();
    update_nfc_indicator();
    update_wardriver_indicator();
    instance.setBrightness(DEVICE_MAX_BRIGHTNESS_LEVEL);

    // Bring the motion-wake accelerometer up to its default state before
    // loading settings — settings_screen_load() will flip it off again if
    // the user has it disabled in /Settings/settings.txt. Doing this here
    // (rather than at the static-init / declaration site) means it happens
    // after instance.begin() has finished bringing the BHI260 firmware up.
    clock_screen_set_motion_wake(true);

    // Restore persisted settings from the SD card (if mounted and file exists).
    // Called after the default setBrightness so a saved brightness wins.
    startup_trace_mark(StartupStage::Settings,millis());
    crash_stage(CrashLane::UI,"Load watch settings");
    settings_screen_load();

    // Restore Date & Time after the legacy SD settings have been read.
    startup_trace_mark(StartupStage::Timezone,millis());
    timezone_init();
    timezone_load_on_boot();

    // Saved station access is brokered by WiFi Manager. Legacy /wifi.txt
    // is never automatically imported or allowed to override Vault policy.
    startup_trace_mark(StartupStage::RadioStartup,millis());
    crash_stage(CrashLane::UI,"Radio startup");
    radio_control_begin(boot_recovery_active());
    if(!boot_recovery_active() && radio_mode_allows(RadioKind::Wifi)){
        boot_risk_set(BootRisk::AutoWifi);
        wifi_creds_autoconnect();
        boot_risk_set(BootRisk::None);
    }
    else if(boot_recovery_active())Serial.println("[boot] Recovery: automatic WiFi and add-on startup skipped; manual controls available");
    power_note_activity(millis());
    startup_trace_mark(StartupStage::GpsDiagnostics,millis());
    crash_stage(CrashLane::UI,"GPS and diagnostics startup");
    gps_service_init();
    i2c_bus_runtime(true);
    diagnostics_init();
    diagnostics_set_home(clock_screen);
#ifdef TWATCH_ADDON_SDK
    if(!boot_recovery_active())json_autostart_begin();
#endif
    // UI ownership stays on the board's Arduino Core 1. Give its loop
    // precedence over the flexible background workers once boot is ready.
#ifdef ARDUINO_RUNNING_CORE
    static_assert(ARDUINO_RUNNING_CORE == watch_tasks::ui_core, "UI core changed");
#endif
    watch_tasks::prioritize_ui();
    startup_trace_mark(StartupStage::FirstFrame,millis());
    crash_mark(CrashLane::UI,"Diagnostics","Startup","First home or onboarding frame");
    lv_refr_now(NULL);
    crash_mark(CrashLane::UI,"Diagnostics","Startup complete","Ready");
}

void loop()
{
    const bool tracing_startup=startup_trace_active();
    if(rescue_boot){
        // Display/touch service only. No normal loop accessing uninitialized
        // screens, power policy, storage, radios or add-on tasks.
        if(tracing_startup)startup_trace_mark(StartupStage::Rescue,millis());
        qspi_display_service();lv_timer_handler();delay(10);if(tracing_startup)startup_trace_loop_completed(millis());return;
    }
    if(tracing_startup)startup_trace_mark(StartupStage::LoopHardware,millis());
    qspi_display_service(); // reap without blocking, request repaint after late recovery
    DIAG_RUN(HardwareEvents, instance.loop()); // required for power button and PMU event dispatch
    if(tracing_startup)startup_trace_mark(StartupStage::LoopPower,millis());
    DIAG_RUN(Power, power_tick(millis(), false)); // process the hold first, inactivity after touch/Back
    if (power_shutting_down()) { gps_track_reminder_tick(); delay(5); return; }
    if(tracing_startup)startup_trace_mark(StartupStage::LoopWifi,millis());
    wifi_manager_tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopRadio,millis());
    radio_control_tick();
    gps_track_reminder_tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopMouse,millis());
    mouse_hid_tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopLayout,millis());
    layout_manager_screen_tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopRecordMirror,millis());
    record_mirror::tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopAssist,millis());
    assist_manager_tick();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopApiAlarm,millis());
    static BackgroundMaintenance maintenance;
    const bool grouping=power_mode()==PowerMode::Saving && power_options().polling;
    const bool check_schedule=maintenance.begin(millis(),grouping);
    api_client_tick(check_schedule);
    DIAG_RUN(Alarm, alarm_service_audio()); // PMU rail cleanup on UI, not I2S worker
    recovery_service();
    if(tracing_startup)startup_trace_mark(StartupStage::LoopUi,millis());
    diagnostics_ui_handler(); // UI heartbeat before legacy background calls
    if(tracing_startup)startup_trace_mark(StartupStage::LoopInput,millis());
    edge_navigation_tick();
    pin_lock_enforce();
#ifdef TWATCH_ADDON_SDK
    addon_sdk_ui_tick();
#endif

    // The falling edge is latched by the ISR; release/hold are sampled by
    // the UI owner, so one physical press cannot trigger both actions.
    static bool back_down=false,back_consumed=false,back_home_allowed=false;
    static uint32_t back_at=0,last_back_ms=0;
    const uint32_t back_now=millis();
    const bool edge=event_take_back();
    const bool low=digitalRead(0)==LOW;
    if(!back_down&&edge&&(power_screen_off()||back_now-last_back_ms>=250)){
        panel_screen_physical_input();
        edge_navigation_cancel();
        back_down=true;back_at=back_now;
        const bool deep_wake=power_mode()==PowerMode::DeepSleep||power_shutting_down();
        back_consumed=power_back_button_down(back_now)||onboarding_screen_is_active();
        // Waking an unlocked blank display still consumes a short press, but
        // a continuing hold can return Home. Deep-sleep boot and PIN stay reserved.
        back_home_allowed=!deep_wake&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!onboarding_screen_is_active();
        if(!back_consumed || (pin_lock_active()&&!power_screen_off())){
            power_note_activity(back_now);dim_reset_activity();
            if(clock_vibrate)instance.vibrator();
        }
    }
    if(back_down){
        if(!power_screen_off()&&!power_screen_locked())power_note_activity(back_now);
        if(back_home_allowed&&back_now-back_at>=BACK_HOME_HOLD_MS){
            back_home_allowed=false;back_consumed=true;
            if(!power_screen_off()&&!power_screen_locked()&&!pin_lock_active())navigation_return_home();
        }
        if(!low){
            if(!back_consumed&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active())navigation_back_step();
            power_back_button_up(back_now);
            back_down=false;last_back_ms=back_now;
        }
    }

    // Feed NMEA results to the UI-owned TinyGPSPlus fields while GPS is on
    if (gps_screen_is_powered()) {
        DIAG_RUN(GPS, gps_service_tick());
    }

    // LVGL records input during its handler, including short taps that can
    // start and finish between loop samples. A held pointer also counts.
    bool touch_held = false;
    bool touch_scrolling = false;
    {
        DiagScope diag_touch(DiagStage::TouchHaptic);
        static lv_indev_state_t prev_touch = LV_INDEV_STATE_RELEASED;
        lv_indev_t *indev = lv_indev_get_next(NULL);
        while (indev) {
            if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
                lv_indev_state_t state = lv_indev_get_state(indev);
                touch_held = state == LV_INDEV_STATE_PRESSED;
                touch_scrolling = lv_indev_get_scroll_obj(indev) != nullptr;
                if (!power_screen_off() && state == LV_INDEV_STATE_PRESSED) {
                    power_note_activity(millis());
                    dim_reset_activity();
                    if (clock_vibrate && prev_touch == LV_INDEV_STATE_RELEASED)
                        instance.vibrator();
                }
                if (!power_screen_off() && prev_touch == LV_INDEV_STATE_PRESSED && state == LV_INDEV_STATE_RELEASED)
                    power_note_activity(millis());
                prev_touch = state;
                break;
            }
            indev = lv_indev_get_next(indev);
        }
    }

    const uint32_t display_idle_ms = lv_display_get_inactive_time(lv_display_get_default());
    if (!power_screen_off() && power_note_display_activity(millis(), display_idle_ms))
        dim_reset_activity();
    DIAG_RUN(Power, power_tick(millis())); // inactivity evaluated after this frame's input
    if (power_shutting_down()) { delay(5); return; }

    // A retained SX1262 may already have a packet. The sleep transaction
    // has released SPI and storage, so service it before the next UI slice.
    if(power_mode()==PowerMode::Saving && power_options().lora_rx &&
       radio_mode_allows(RadioKind::LoRa) && meshtastic_rx_pending()){
        meshtastic_rx_woke();
        DIAG_RUN(Meshtastic, meshtastic_bg_tick());
    }

    // Process confirmed wrist events before choosing the panel refresh
    // cadence. Button, touch and pending LoRa traffic retain priority.
    DIAG_RUN(Motion, motion_wake_poll());

    // Dim timer: check every loop iteration for low latency
    if (!power_screen_off() && !power_screen_locked() && power_navigation_active())
        dim_reset_activity();
    if (!power_screen_off() && s_dim_timeout_ms > 0 && !s_is_dimmed) {
        if (millis() - s_last_activity_ms >= s_dim_timeout_ms) {
            s_is_dimmed = true;
            DIAG_RUN(Power, instance.setBrightness(s_dim_brightness));
        }
    }

    // Input, power and rendering are serviced before any cooperative job.
    // Keep shared buses on this task until their dedicated managers exist.
    // A slow job can still stall this task, but cannot be compounded by an
    // entire batch of other slow jobs before input is checked again.
    const bool transition = s_lvgl_priority_cycles > 0;
    // Protect continuous drags and the brief post-release animation window.
    // Give background work a bounded service opportunity during long drags.
    const bool interacting = !power_screen_off() &&
        (touch_held || touch_scrolling || display_idle_ms < 500);
    // Increase the opportunity to render dirty regions during drag/momentum,
    // without allocating a larger framebuffer or forcing full-screen redraws.
    // Preserve an already faster configured cadence and restore it at idle.
    static uint32_t refresh_period=LV_DEF_REFR_PERIOD;
    const bool want_fast = !power_screen_off() && (transition || interacting);
    const uint32_t desired_period=power_screen_off()?100u:(want_fast&&LV_DEF_REFR_PERIOD>20?20u:LV_DEF_REFR_PERIOD);
    if (desired_period != refresh_period) {
        if (auto* timer=lv_display_get_refr_timer(lv_display_get_default())) {
            lv_timer_set_period(timer,desired_period);
            if(desired_period<refresh_period)lv_timer_ready(timer);
        }
        refresh_period=desired_period;
    }
    diagnostics_set_interacting(interacting);
    if(!transition&&!interacting&&!power_screen_off()&&!power_motion_glance()) DIAG_RUN(Artwork, tools_artwork_tick());
    static uint32_t last_status_pass = 0, last_job_pass = 0;
    const uint32_t ui_now = millis();
    const auto policy = BackgroundPolicy::select(power_mode()==PowerMode::Saving,
        power_options().polling, interacting || transition || webpanel_is_running() || usb_sd_is_running());
    const bool status_due = !interacting || uint32_t(ui_now-last_status_pass)>=policy.dragStatusMs;
    const bool jobs_due = !interacting || uint32_t(ui_now-last_job_pass)>=policy.dragJobMs;
    if (s_lvgl_priority_cycles > 0) --s_lvgl_priority_cycles;
    if(tracing_startup)startup_trace_mark(StartupStage::LoopSecondUi,millis());
    pin_lock_enforce();
    diagnostics_ui_handler();
    if(!interacting&&!transition&&!power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&!recovery_safe_mode()){
        crash_history_service();flash_preferences_service();
    }
    if (power_shutting_down()) return;
    static BackgroundProfile previous=BackgroundProfile::Normal;
    const bool grouped=grouping && check_schedule;
    if(grouped || previous!=policy.profile){
        diagnostics_scheduler_profile(policy.profile,grouped);
        previous=policy.profile;
    }
    if(tracing_startup)startup_trace_mark(StartupStage::LoopNetwork,millis());
    if(maintenance.syncDue(ui_now,policy,grouped,timezone_bg_urgent())) {
        DIAG_RUN(Network, timezone_bg_tick());
    }
    if(weather_is_fetching()) weather_bg_tick();
    if (power_shutting_down()) return;

    // Status sampling is independent of the low-priority wardriver flush.
    // Keep alarm deadlines independent of display/indicator scheduling.
    if(tracing_startup)startup_trace_mark(StartupStage::LoopStatus,millis());
    static uint32_t last_alarm_pass = 0;
    if (uint32_t(millis()-last_alarm_pass)>=policy.alarmMs) {
        last_alarm_pass=millis();
        DIAG_RUN(Alarm, alarm_tick());
    }
    if (millis() - last_update_ms >= policy.statusMs && !transition && status_due) {
        last_status_pass = millis();
        last_update_ms = millis();
        DIAG_RUN(RTC, status_cache_poll_clock());
        static BackgroundInterval battery;
        if(battery.take(millis(), policy.batteryMs())){
            DIAG_RUN(Battery, power_sample_battery());
        }
        // SD recovery/removal is a service, not merely decoration; keep it
        // running regardless of the screen. RTC and battery caches also stay live.
        if(tracing_startup)startup_trace_mark(StartupStage::LoopSd,millis());
        DIAG_RUN(SDDetect, update_sd_indicator());
        if(tracing_startup)startup_trace_mark(StartupStage::LoopIndicators,millis());
        if(lv_screen_active()==clock_screen&&!power_screen_off()) {
            update_clock();
            layout_battery_indicators();
            update_battery();
            DIAG_RUN(Indicators, update_lora_indicator());
            DIAG_RUN(Indicators, update_bt_indicator());
            DIAG_RUN(Indicators, update_wifi_indicator());
            DIAG_RUN(Indicators, update_nfc_indicator());
            DIAG_RUN(Indicators, update_scan_indicators());
            DIAG_RUN(Indicators, update_wardriver_indicator());
        }
        if (!power_screen_off() && configuration_screen_is_active())
            DIAG_RUN(Indicators, configuration_screen_update());
    }

    if(tracing_startup)startup_trace_mark(StartupStage::LoopJobs,millis());
    enum Job : unsigned {
        ScanRadio, Portal, Web, Console, Screenshot, Mesh, AirTag, Flipper,
        Skimmer, EvilTwin, Flock, ThreatRadar, Handshake, Phone, EspNow,
        Pager, Ping, Port, Nfc, NfcWrite, NfcMemory, Mifare,
        Wardriver, JobCount
    };
    static UiScheduler scheduler;
    static uint32_t wardriver_at = 0;
    // A short time budget between UI passes. This is cooperative, not a
    // deadline guarantee: once a synchronous driver is entered it may block.
    const uint32_t slice_start = millis();
    if (!transition && !s_lvgl_priority_cycles && jobs_due) {
        last_job_pass = millis();
        unsigned remaining=JobCount, dispatched=0;
        while (remaining) {
            int job = scheduler.nextInSlice(JobCount,remaining,[&](unsigned i) {
                if (i >= AirTag && i <= Handshake && usb_sd_is_running()) return false;
                if (radio_usb_spi_paused() && (i==Mesh||i==Pager||i==Nfc||i==NfcWrite||i==NfcMemory||i==Mifare)) return false;
                if (i == Screenshot && pin_lock_active()) return false;
                switch (i) {
                    case Mesh: return meshtastic_is_active();
                    case AirTag: return airtag_bg_tick_ready();
                    case Flipper: return flipper_bg_tick_ready();
                    case Skimmer: return skimmer_bg_tick_ready();
                    case EvilTwin: return evil_twin_bg_tick_ready();
                    case Flock: return flock_bg_tick_ready();
                    case ThreatRadar: return threatradar_bg_tick_ready();
                    case Handshake: return handshake_bg_tick_ready();
                    case Phone: return phone_link_active();
                    case EspNow: return esp_now_link_is_active();
                    case Pager: return pager_is_running();
                    case Ping: return pingsweep_poll_ready();
                    case Port: return portscan_poll_ready();
                    case Nfc: return nfc_screen_worker_ready();
                    case NfcWrite: return nfc_write_screen_worker_ready();
                    case NfcMemory: return nfc_memory_screen_worker_ready();
                    case Mifare: return mifare_screen_worker_ready();
                    case Wardriver: return uint32_t(millis()-wardriver_at) >= policy.wardriverMs;
                    default: return true;
                }
            });
            if (job < 0) break;
            ++dispatched;
            switch (job) {
                case ScanRadio: DIAG_RUN(ScanRadio, scan_radio_tick(); scan_engine_tick()); break;
                case Portal: DIAG_RUN(CaptivePortal, evil_portal_tick()); break;
                case Web: DIAG_RUN(Web, webpanel_tick()); break;
                case Console: DIAG_RUN(Console, console_serial_tick()); break;
                case Screenshot: DIAG_RUN(ScreenshotSD, screenshot_poll()); break;
                case Mesh: DIAG_RUN(Meshtastic, meshtastic_bg_tick()); break;
                case AirTag: DIAG_RUN(AirTagSD, airtag_bg_tick()); break;
                case Flipper: DIAG_RUN(FlipperSD, flipper_bg_tick()); break;
                case Skimmer: DIAG_RUN(SkimmerSD, skimmer_bg_tick()); break;
                case EvilTwin: DIAG_RUN(EvilTwinSD, evil_twin_bg_tick()); break;
                case Flock: DIAG_RUN(FlockSD, flock_bg_tick()); break;
                case ThreatRadar: DIAG_RUN(ThreatRadarSD, threatradar_bg_tick()); break;
                case Handshake: DIAG_RUN(HandshakeSD, handshake_bg_tick()); break;
                case Phone: DIAG_RUN(Phone, phone_link_bg_tick()); break;
                case EspNow: DIAG_RUN(EspNow, esp_now_link_bg_tick()); break;
                case Pager: DIAG_RUN(Pager, pager_bg_tick()); break;
                case Ping: DIAG_RUN(ScanResultsSD, pingsweep_poll()); break;
                case Port: DIAG_RUN(ScanResultsSD, portscan_poll()); break;
                case Nfc: DIAG_RUN(NFC, nfc_screen_worker()); break;
                case NfcWrite: DIAG_RUN(NFCWrite, nfc_write_screen_worker()); break;
                case NfcMemory: DIAG_RUN(NFCMemory, nfc_memory_screen_worker()); break;
                case Mifare: DIAG_RUN(MIFARE, mifare_screen_worker()); break;
                case Wardriver:
                    wardriver_at = millis();
                    if (!usb_sd_is_running()) DIAG_RUN(WardriverSD, wardriver_bg_tick());
                    if (!power_screen_off() && wardriver_screen_is_active()) DIAG_RUN(WardriverSD, wardriver_screen_update());
                    break;
            }
            if (interacting || millis() - slice_start >= policy.sliceMs || s_lvgl_priority_cycles || power_shutting_down()) break;
        }
        diagnostics_scheduler_slice(millis()-slice_start,dispatched,JobCount-remaining-dispatched);
    }
    if(tracing_startup)startup_trace_mark(StartupStage::LoopFinalUi,millis());
    pin_lock_enforce();
    diagnostics_ui_handler();
    // Block rather than spin/yield at the higher UI priority: low-priority
    // workers and idle cleanup need real scheduling opportunities.
    // Give idle tasks and background workers more CPU when no visible interaction
    // is underway; active input and Panel retain their low-latency cadence.
    if(tracing_startup)startup_trace_mark(StartupStage::LoopWait,millis());
    if(power_screen_off() && power_idle_allowed() && !webpanel_is_running() && !usb_sd_is_running()){
        const uint32_t now=millis();
        BackgroundWait wait(true);
        wait.limit(power_idle_wait_ms(now));
        wait.limit(BackgroundWait::remaining(now,last_alarm_pass,policy.alarmMs));
        wait.limit(BackgroundWait::remaining(now,last_update_ms,policy.statusMs));
        wait.limit(BackgroundWait::remaining(now,wardriver_at,policy.wardriverMs));
        wait.limit(maintenance.remaining(now,policy));
        if(back_down || transition || event_service_pending())wait.limit(5);
        diagnostics_scheduler_wait(wait.ms,event_idle_wait(wait.ms));
        if(tracing_startup)startup_trace_loop_completed(millis());
        return;
    }
    const auto pause = pdMS_TO_TICKS(power_screen_off() ? 5 : (interacting||transition||webpanel_is_running()?2:4));
    vTaskDelay(pause ? pause : 1);
    if(tracing_startup)startup_trace_loop_completed(millis());
}

