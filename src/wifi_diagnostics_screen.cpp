#include "screen_owner.h"
#include "radio_manager.h"
#include "wifi_diagnostics_screen.h"
#include "wifi_manager.h"
#include "connectivity_manager.h"
#include "tool_policy.h"
#include "wifi_audit_screen.h"
#include "tools_screen.h"
#include <LilyGoLib.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_bt.h>

static lv_obj_t *wifi_screen_root,*status_label,*gateway_label;
static lv_obj_t *val_mode,*val_mac,*val_channel,*val_ssid,*val_ip,*val_rssi,*val_tx_power;

static const char *mode_name(wifi_mode_t m)
{
    switch (m) {
    case WIFI_MODE_NULL: return "OFF";
    case WIFI_MODE_STA:  return "Station";
    case WIFI_MODE_AP:   return "Access Point";
    case WIFI_MODE_APSTA:return "AP + Station";
    default:             return "?";
    }
}

static bool radio_is_on()
{
    return WiFi.getMode() != WIFI_MODE_NULL;
}

static void update_status()
{
    if(radio_job_busy()){
        lv_label_set_text_fmt(status_label,"Radio busy: %s",radio_job_name(radio_manager_stats().job));
    }else if(radio_session_active()!=RadioSession::None){
        lv_label_set_text(status_label,radio_session_active()==RadioSession::Survey?"Wireless survey active":"ESP-NOW active");
    }else lv_label_set_text(status_label, radio_is_on() ? "Radio: ON" : "Radio: OFF");
    if(gateway_label)lv_label_set_text_fmt(gateway_label,"Gateway: %s",connectivity_route_name(connectivity_manager_status().internet));
}

// Build one label-on-the-left / value-on-the-right row inside the data
// panel. Identical styling to the GPS and LoRa screens' equivalent helper
// so the three radio screens feel like siblings.
static void make_data_row(lv_obj_t *parent, const char *field, lv_obj_t **val_out)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 36);
    lv_obj_set_style_bg_color(row, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 0, LV_PART_MAIN);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
    lv_obj_set_style_border_color(row, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(row, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(row);
    lv_obj_set_style_text_color(lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(lbl, field);
    lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *val = lv_label_create(row);
    lv_obj_set_style_text_color(val, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(val, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(val, "--");
    lv_obj_align(val, LV_ALIGN_RIGHT_MID, 0, 0);

    *val_out = val;
}

static void on_wifi_update(lv_timer_t *)
{
    // The toggle reconciliation + 7 label updates below are pure UI; skip
    // entirely when the screen isn't visible so the per-second cost of
    // esp_wifi_get_mode / get_mac / get_max_tx_power / get_channel +
    // WiFi.SSID/localIP/RSSI is only paid while the user is looking.
    if (!wifi_diagnostics_screen_is_active()) return;

    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);

    update_status();

    if (mode == WIFI_MODE_NULL) {
        lv_label_set_text(val_mode,     "OFF");
        lv_label_set_text(val_mac,      "--");
        lv_label_set_text(val_channel,  "--");
        lv_label_set_text(val_ssid,     "--");
        lv_label_set_text(val_ip,       "--");
        lv_label_set_text(val_rssi,     "--");
        lv_label_set_text(val_tx_power, "--");
        return;
    }

    lv_label_set_text(val_mode, mode_name(mode));

    // MAC address — STA interface, even in AP mode (the AP MAC differs by
    // one bit but STA is what shows up on most routers' association lists).
    uint8_t mac[6] = {0};
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    char buf[32];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    lv_label_set_text(val_mac, buf);

    // TX power — esp_wifi reports it in 0.25 dBm units. Pull it once per
    // tick rather than at toggle time so a setting change elsewhere shows
    // up here without a screen reload.
    int8_t tx_q = 0;
    esp_wifi_get_max_tx_power(&tx_q);
    snprintf(buf, sizeof(buf), "%.1f dBm", tx_q * 0.25f);
    lv_label_set_text(val_tx_power, buf);

    // Channel — only meaningful while STA is associated with something.
    // esp_wifi_get_channel returns 0 between associations, so render "--"
    // in that case rather than a misleading "0".
    uint8_t primary = 0;
    wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&primary, &sec);

    bool connected = (WiFi.status() == WL_CONNECTED);
    if (connected) {
        snprintf(buf, sizeof(buf), "%u", (unsigned)primary);
        lv_label_set_text(val_channel, buf);

        String ssid = WiFi.SSID();
        lv_label_set_text(val_ssid, ssid.length() ? ssid.c_str() : "--");

        IPAddress ip = WiFi.localIP();
        snprintf(buf, sizeof(buf), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        lv_label_set_text(val_ip, buf);

        snprintf(buf, sizeof(buf), "%d dBm", WiFi.RSSI());
        lv_label_set_text(val_rssi, buf);
    } else {
        lv_label_set_text(val_channel, primary ? String(primary).c_str() : "--");
        lv_label_set_text(val_ssid,    "--");
        lv_label_set_text(val_ip,      "--");
        lv_label_set_text(val_rssi,    "--");
    }
}

void wifi_diagnostics_screen_create()
{
    if(wifi_screen_root)return;
    wifi_screen_root = owned_screen_create("tool:wifi-audit/diagnostics","wifi diagnostics");

    lv_obj_set_style_bg_color(wifi_screen_root, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(wifi_screen_root, 0, LV_PART_MAIN);

    // Title
    lv_obj_t *title = lv_label_create(wifi_screen_root);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_label_set_text(title, "WiFi Network Diagnostics");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 25);

    // Status label (right of toggle)
    status_label = lv_label_create(wifi_screen_root);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 0, 76);
    gateway_label=lv_label_create(wifi_screen_root);
    lv_obj_set_width(gateway_label,320);lv_label_set_long_mode(gateway_label,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(gateway_label,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_align(gateway_label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(gateway_label,LV_ALIGN_TOP_MID,0,105);
    update_status();

    // Data panel — same dimensions and 7 rows as the LoRa screen so the
    // bottom of the table lands at the same y on both screens.
    lv_obj_t *data_panel = lv_obj_create(wifi_screen_root);
    lv_obj_set_size(data_panel, 380, 252);
    lv_obj_align(data_panel, LV_ALIGN_TOP_MID, 0, 136);
    lv_obj_set_style_bg_color(data_panel, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(data_panel, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(data_panel, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(data_panel, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(data_panel, 0, LV_PART_MAIN);
    lv_obj_clear_flag(data_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(data_panel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_layout(data_panel, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(data_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(data_panel, 0, LV_PART_MAIN);

    make_data_row(data_panel, "Mode",     &val_mode);
    make_data_row(data_panel, "MAC",      &val_mac);
    make_data_row(data_panel, "Channel",  &val_channel);
    make_data_row(data_panel, "SSID",     &val_ssid);
    make_data_row(data_panel, "IP",       &val_ip);
    make_data_row(data_panel, "RSSI",     &val_rssi);
    make_data_row(data_panel, "TX Power", &val_tx_power);

    lv_timer_create(on_wifi_update, 1000, NULL);
}

void wifi_diagnostics_screen_show(){
    if(!tool_policy_enabled("tool:wifi-audit/diagnostics"))return;
    wifi_diagnostics_screen_create();lv_scr_load(wifi_screen_root);on_wifi_update(nullptr);
}
bool wifi_diagnostics_screen_is_active(){return wifi_screen_root&&lv_screen_active()==wifi_screen_root;}
bool wifi_diagnostics_screen_back(){if(!wifi_diagnostics_screen_is_active())return false;wifi_audit_return();return true;}
