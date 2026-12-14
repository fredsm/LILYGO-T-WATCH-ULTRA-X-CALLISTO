#include "screen_owner.h"
#include "radio_control_ui.h"
#include "radio_power.h"
#include "wifi_manager.h"
#include "network_access.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include "radio_manager.h"
#include "wifi_screen.h"
#include "wifi_creds.h"
#include "vault_manager.h"
#include "encryption_manager.h"
#include <LilyGoLib.h>
#include <WiFi.h>
#include <string.h>

// Defined in tools_screen.cpp
void tools_screen_show();

// Core WiFi connection UI phases; LAN discovery belongs to its own tool.
enum WifiState {
    WST_IDLE,        // nothing scanned yet
    WST_SCANNING,    // async site survey running
    WST_LIST,        // network list shown, tap to connect
    WST_PASSWORD,    // entering a network password
    WST_CONNECTING,  // WiFi.begin() in progress
    WST_CONNECTED,   // associated to a network
};

static lv_obj_t *wifi_screen;
static lv_obj_t *status_label;
static lv_obj_t *pw_label;
static lv_obj_t *pw_ta;
static lv_obj_t *btn_row;
static lv_obj_t *btn1, *btn1_label;
static lv_obj_t *btn2, *btn2_label;
static lv_obj_t *list_box;
static lv_obj_t *keyboard,*power_sw,*radio_label,*internet_sw,*internet_lbl;

static WifiState s_state = WST_IDLE;
static uint32_t s_radio_notice_at=0;
static bool s_radio_notice=false;
static int       s_net_count = 0;
static int       s_pending   = -1;   // network index awaiting a password

// ---- list rendering --------------------------------------------------------

static lv_obj_t *make_card(bool clickable)
{
    lv_obj_t *card = lv_obj_create(list_box);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(card, 2, LV_PART_MAIN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(card, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    if (clickable) lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    return card;
}

static void add_text(lv_obj_t *card, const char *txt, const lv_font_t *font, lv_color_t col)
{
    lv_obj_t *l = lv_label_create(card);
    lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, col, LV_PART_MAIN);
    lv_label_set_text(l, txt);
}

static void placeholder(const char *txt)
{
    lv_obj_t *l = lv_label_create(list_box);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_make(0x00, 0x66, 0x00), LV_PART_MAIN);
    lv_label_set_text(l, txt);
    // float out of the flex flow so we can centre absolutely in the list box.
    lv_obj_add_flag(l, LV_OBJ_FLAG_FLOATING);
    lv_obj_center(l);
}

static void on_net_clicked(lv_event_t *e);

static void show_networks()
{
    lv_obj_clean(list_box);
    if (s_net_count == 0) { placeholder("No networks found"); return; }
    for (int i = 0; i < s_net_count; i++) {
        const auto* net=wifi_discovery_network(i);
        if(!net)continue;
        lv_obj_t *card = make_card(net->ssid[0]);
        if(net->ssid[0])lv_obj_add_event_cb(card, on_net_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        add_text(card, net->ssid[0] ? net->ssid : "(hidden)",
                 &lv_font_montserrat_20, lv_color_white());
        char det[48];
        snprintf(det, sizeof(det), "%d dBm   ch %d   %s",
                 (int)net->rssi, net->channel,
                 net->open ? "open" : "secured");
        add_text(card, det, &lv_font_montserrat_14, lv_color_make(0x99, 0x99, 0x99));
    }
}

// ---- status / buttons ------------------------------------------------------

static void update_status()
{
    char buf[80];
    const char *txt = buf;
    lv_color_t  col = lv_color_make(0x88, 0x88, 0x88);

    switch (s_state) {
    case WST_IDLE:
        txt = "Tap SCAN to survey nearby networks";
        break;
    case WST_SCANNING:
        txt = "Scanning...";
        col = lv_color_make(0xFF, 0xCC, 0x00);
        break;
    case WST_LIST:
        snprintf(buf, sizeof(buf), "%d networks - tap one to connect", s_net_count);
        break;
    case WST_PASSWORD:
        txt = vault::configured()?"Password (connect only; save in Vault)":"Enter the network password";
        col = lv_color_make(0xFF, 0xCC, 0x00);
        break;
    case WST_CONNECTING:
        txt = "Connecting...";
        col = lv_color_make(0xFF, 0xCC, 0x00);
        break;
    case WST_CONNECTED: {
        IPAddress ip=WiFi.localIP();
        snprintf(buf,sizeof(buf),"%s  %u.%u.%u.%u",WiFi.SSID().c_str(),ip[0],ip[1],ip[2],ip[3]);
        col=lv_color_hex(0x00cc66);break;
    }
    }
    if(s_radio_notice && uint32_t(millis()-s_radio_notice_at)<3000){
        txt="Radio busy - try again";col=lv_color_make(0xFF,0xCC,0x00);
    }else s_radio_notice=false;
    lv_label_set_text(status_label, txt);
    lv_obj_set_style_text_color(status_label, col, LV_PART_MAIN);
}

static void update_buttons()
{
    if (s_state == WST_PASSWORD) {
        lv_obj_add_flag(btn_row, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(btn_row, LV_OBJ_FLAG_HIDDEN);

    bool two = (s_state == WST_CONNECTED||s_state == WST_CONNECTING||wifi_manager_connected());
    if (two) {
        lv_label_set_text(btn1_label,s_state==WST_SCANNING?"STOP SCAN":s_state==WST_CONNECTING?"CONNECTING...":"SCAN");
        lv_obj_set_style_bg_color(btn1,
            lv_color_make(0x00, 0x88, 0xCC), LV_PART_MAIN);
        lv_label_set_text(btn2_label, "DISCONNECT");
        lv_obj_clear_flag(btn2, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(btn1, LV_ALIGN_LEFT_MID,  6, 0);
        lv_obj_align(btn2, LV_ALIGN_RIGHT_MID, -6, 0);
    } else {
        const char *l = (s_state == WST_SCANNING)   ? "STOP SCAN" :
                        (s_state == WST_CONNECTING) ? "CONNECTING..." : "SCAN";
        lv_label_set_text(btn1_label, l);
        lv_obj_set_style_bg_color(btn1, lv_color_black(), LV_PART_MAIN);
        lv_obj_add_flag(btn2, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(btn1, LV_ALIGN_CENTER, 0, 0);
    }
}

// ---- WiFi flow -------------------------------------------------------------

static void enter_password_mode()
{
    char buf[48];
    snprintf(buf, sizeof(buf), "Password for %s", wifi_discovery_network(s_pending)->ssid);
    lv_label_set_text(pw_label, buf);
    lv_textarea_set_text(pw_ta, "");
    lv_obj_clear_flag(pw_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(pw_ta,    LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(list_box,   LV_OBJ_FLAG_HIDDEN);
    watch_keyboard_show(keyboard, pw_ta);
}

static void exit_password_mode()
{
    lv_obj_add_flag(pw_label,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(pw_ta,     LV_OBJ_FLAG_HIDDEN);
    watch_keyboard_hide(keyboard);
    lv_obj_clear_flag(list_box, LV_OBJ_FLAG_HIDDEN);
}

static void busy_notice(){s_radio_notice=true;s_radio_notice_at=millis();}
static void begin_connect(const char* ssid,const char* pass){
    if(!wifi_manager_connect(ssid,pass)){busy_notice();s_state=WST_LIST;return;}
    s_state=WST_CONNECTING;
}
static void on_net_clicked(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if(s_state!=WST_LIST)return;
    if (idx < 0 || idx >= s_net_count || !wifi_discovery_network(idx)) return;
    s_pending = idx;
    char known_pass[64];
    if (wifi_discovery_network(idx)->open) {
        begin_connect(wifi_discovery_network(idx)->ssid, nullptr);
    } else if (wifi_creds_pass_for(wifi_discovery_network(idx)->ssid, known_pass, sizeof(known_pass))) {
        begin_connect(wifi_discovery_network(idx)->ssid, known_pass);   // remembered — no keyboard
    } else {
        s_state = WST_PASSWORD;
        enter_password_mode();
    }
    encryption::clear(known_pass,sizeof(known_pass));
    update_status();
    update_buttons();
}

static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY && s_pending >= 0 && wifi_discovery_network(s_pending)) {
        begin_connect(wifi_discovery_network(s_pending)->ssid, lv_textarea_get_text(pw_ta));
    } else {
        s_state = WST_LIST;   // cancelled
    }
    exit_password_mode();lv_textarea_set_text(pw_ta,"");
    update_status();
    update_buttons();
}

static void start_scan()
{
    if(!wifi_discovery_start()){
        busy_notice();return;
    }
    s_net_count=0;
    lv_obj_clean(list_box);
    placeholder("Listening for access points...");
    s_state = WST_SCANNING;
}

static void on_btn1(lv_event_t *)
{
    if(s_state==WST_SCANNING)wifi_discovery_stop();
    else if(s_state==WST_IDLE||s_state==WST_LIST||s_state==WST_CONNECTED)start_scan();
    update_status();
    update_buttons();
}

static void on_btn2(lv_event_t *)   // DISCONNECT
{
    if(!wifi_manager_set_powered(false)){busy_notice();update_status();return;}
    s_state = (s_net_count > 0) ? WST_LIST : WST_IDLE;
    if (s_state == WST_LIST) show_networks();
    else { lv_obj_clean(list_box); placeholder("Tap SCAN to begin"); }
    update_status();
    update_buttons();
}


// ---- periodic refresh ------------------------------------------------------

static void refresh_internet(){
    bool on=network_access_enabled();
    if(on)lv_obj_add_state(internet_sw,LV_STATE_CHECKED);else lv_obj_clear_state(internet_sw,LV_STATE_CHECKED);
    lv_label_set_text(internet_lbl,on?"Internet Access: ON":"Internet Access: OFF");
    const auto color=lv_color_hex(on?0x00ff66:0xf0f4f8);
    if(lv_color_to_u32(lv_obj_get_style_text_color(internet_lbl,LV_PART_MAIN))!=lv_color_to_u32(color))lv_obj_set_style_text_color(internet_lbl,color,LV_PART_MAIN);
}
static void on_refresh(lv_timer_t *)
{
    if(!wifi_screen_is_active())return;
    refresh_internet();
    radio_mode_refresh(power_sw,RadioKind::Wifi);
    const auto wifi=radio_power_status(RadioKind::Wifi);
    if(radio_control_pending(RadioKind::Wifi) || (wifi.powered && wifi.mode==RadioMode::Off) ||
       (!wifi.powered && wifi.mode==RadioMode::On))
        lv_label_set_text(radio_label,radio_control_status(RadioKind::Wifi));
    else lv_label_set_text_fmt(radio_label,"%s / %s",wifi.powered?"ON":"OFF",radio_power_state(wifi.state));
    const auto color=lv_color_hex(radio_control_pending(RadioKind::Wifi)?0xffcc44:radio_control_powered(RadioKind::Wifi)?0x00ff66:0xf0f4f8);
    if(lv_color_to_u32(lv_obj_get_style_text_color(radio_label,LV_PART_MAIN))!=lv_color_to_u32(color))lv_obj_set_style_text_color(radio_label,color,LV_PART_MAIN);
    if(radio_control_driver_busy())return;
    if(s_state!=WST_SCANNING&&s_state!=WST_PASSWORD&&wifi_manager_connection_state()==WifiConnectionState::Connecting)s_state=WST_CONNECTING;
    if(s_state==WST_IDLE&&wifi_manager_connected())s_state=WST_CONNECTED;
    switch (s_state) {
    case WST_SCANNING: {
        auto state=wifi_discovery_state();
        if(state==WifiDiscoveryState::Complete){
            s_net_count=wifi_discovery_count();
            s_state=WST_LIST;
            show_networks();
        }else if(state!=WifiDiscoveryState::Running){
            s_state=WST_IDLE;
            lv_obj_clean(list_box);
            placeholder(state==WifiDiscoveryState::Cancelled ? "Scan cancelled" : "Scan failed / radio unavailable");
        }
        break;
    }
    case WST_CONNECTING:
        if(wifi_manager_connection_state()!=WifiConnectionState::Connecting){
            s_state=wifi_manager_connected()?WST_CONNECTED:WST_LIST;
            if(s_state==WST_CONNECTED){lv_obj_clean(list_box);placeholder("Connected. SCAN to change networks.");}
            else show_networks();
        }
        break;
    case WST_CONNECTED:
        if(!wifi_manager_connected()){s_state=s_net_count?WST_LIST:WST_IDLE;if(s_net_count)show_networks();else{lv_obj_clean(list_box);placeholder("Tap SCAN to begin");}}
        break;
    default:
        break;
    }
    update_status();
    update_buttons();
}

// ---- layout ----------------------------------------------------------------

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
    // White: this button's bg is a caller-supplied color, so the label
    // stays readable regardless of which one gets passed in.
    lv_obj_set_style_text_color(l, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_center(l);
    if (label_out) *label_out = l;
    return b;
}

// AUTO switch — toggles whether the watch reconnects to the remembered WiFi at
// boot. OFF keeps the radio free for the Scanner/Wardriver (promiscuous hopping).
static void on_auto_switch(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    wifi_creds_set_autoconnect(on);
    if (on) wifi_creds_autoconnect();   // connect right away when enabling
}

void wifi_screen_create()
{
    if(wifi_screen)return;
    wifi_screen = owned_screen_create("WiFi","wifi");
    extern void layout_radio_gesture(lv_event_t*);
    lv_obj_add_event_cb(wifi_screen,layout_radio_gesture,LV_EVENT_GESTURE,nullptr);
    lv_obj_set_style_bg_color(wifi_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(wifi_screen, 0, LV_PART_MAIN);
    lv_obj_clear_flag(wifi_screen, LV_OBJ_FLAG_SCROLLABLE);

    // Title — font_48 to match the PAGER / SETTINGS / analyze headers.
    lv_obj_t *title = lv_label_create(wifi_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_label_set_text(title, "WiFi");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_36,0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);
    power_sw=radio_mode_selector(wifi_screen,RadioKind::Wifi);
    lv_obj_set_size(power_sw,132,40);lv_obj_align(power_sw,LV_ALIGN_TOP_MID,-90,65);
    radio_label=lv_label_create(wifi_screen);lv_obj_set_style_text_font(radio_label,&lv_font_montserrat_14,0);lv_obj_set_width(radio_label,190);lv_obj_set_style_text_align(radio_label,LV_TEXT_ALIGN_CENTER,0);lv_obj_align(radio_label,LV_ALIGN_TOP_MID,70,76);

    // AUTO-connect switch — bottom-centre (the corners are under the rounded
    // bezel and can't be tapped). "AUTO WiFi" label to the left of the switch.
    lv_obj_t *auto_lbl = lv_label_create(wifi_screen);
    lv_obj_set_style_text_font(auto_lbl, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(auto_lbl, lv_color_make(0xAA, 0xAA, 0xAA), LV_PART_MAIN);
    lv_label_set_text(auto_lbl, "AUTO WiFi");
    lv_obj_align(auto_lbl, LV_ALIGN_BOTTOM_MID, -46, -28);

    lv_obj_t *auto_sw = lv_switch_create(wifi_screen);
    lv_obj_set_size(auto_sw, 56, 28);
    lv_obj_align(auto_sw, LV_ALIGN_BOTTOM_MID, 40, -26);
    lv_obj_set_style_bg_color(auto_sw, lv_color_make(0x00, 0xCC, 0x44), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (wifi_creds_autoconnect_enabled()) lv_obj_add_state(auto_sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(auto_sw, on_auto_switch, LV_EVENT_VALUE_CHANGED, NULL);

    internet_lbl=lv_label_create(wifi_screen);
    lv_obj_set_style_text_font(internet_lbl,&lv_font_montserrat_16,0);
    lv_obj_align(internet_lbl,LV_ALIGN_BOTTOM_MID,-36,-61);
    internet_sw=lv_switch_create(wifi_screen);lv_obj_set_size(internet_sw,56,28);
    lv_obj_align(internet_sw,LV_ALIGN_BOTTOM_MID,106,-58);
    lv_obj_set_style_bg_color(internet_sw,lv_color_hex(0x00cc44),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_add_event_cb(internet_sw,[](lv_event_t*){
        const bool saved=network_access_set_enabled(lv_obj_has_state(internet_sw,LV_STATE_CHECKED));
        refresh_internet();if(!saved)lv_label_set_text(internet_lbl,"Internet: save failed");
    },LV_EVENT_VALUE_CHANGED,nullptr);
    refresh_internet();
    status_label = lv_label_create(wifi_screen);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(status_label, "Tap SCAN to survey nearby networks");
    lv_obj_set_width(status_label,350);lv_label_set_long_mode(status_label,LV_LABEL_LONG_DOT);lv_obj_set_style_text_align(status_label,LV_TEXT_ALIGN_CENTER,0);lv_obj_align(status_label, LV_ALIGN_TOP_MID, 0, 111);

    // Password field (hidden until a secured network is chosen)
    pw_label = lv_label_create(wifi_screen);
    lv_obj_set_style_text_font(pw_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(pw_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_label_set_text(pw_label, "Password");
    lv_obj_align(pw_label, LV_ALIGN_TOP_MID, 0, 132);
    lv_obj_add_flag(pw_label, LV_OBJ_FLAG_HIDDEN);

    pw_ta = lv_textarea_create(wifi_screen);
    lv_textarea_set_one_line(pw_ta, true);
    lv_textarea_set_password_mode(pw_ta, true);
    lv_textarea_set_max_length(pw_ta, 63);
    lv_obj_set_size(pw_ta, 350, 44);
    lv_obj_align(pw_ta, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_style_text_font(pw_ta, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(pw_ta, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_color(pw_ta, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_color(pw_ta, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(pw_ta, 1, LV_PART_MAIN);
    lv_obj_add_flag(pw_ta, LV_OBJ_FLAG_HIDDEN);

    // Button row
    btn_row = lv_obj_create(wifi_screen);
    lv_obj_set_size(btn_row, 350, 50);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btn_row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(btn_row, LV_ALIGN_TOP_MID, 0, 134);

    btn1 = make_button(btn_row, 166, 48, lv_color_make(0x00, 0x88, 0xCC), &btn1_label);
    lv_obj_align(btn1, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(btn1, on_btn1, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(btn1_label, "SCAN");

    btn2 = make_button(btn_row, 166, 48, lv_color_make(0x88, 0x22, 0x22), &btn2_label);
    lv_obj_align(btn2, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_add_event_cb(btn2, on_btn2, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(btn2_label, "DISCONNECT");
    lv_obj_add_flag(btn2, LV_OBJ_FLAG_HIDDEN);

    // Scrolling list — networks, then discovered devices
    list_box = lv_obj_create(wifi_screen);
    lv_obj_set_size(list_box, 350, 205);   // keep the list inside the curved display
    lv_obj_align(list_box, LV_ALIGN_TOP_MID, 0, 190);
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

    keyboard = watch_keyboard_create(wifi_screen);
    lv_obj_add_event_cb(keyboard, on_kb_event, LV_EVENT_READY,  NULL);
    lv_obj_add_event_cb(keyboard, on_kb_event, LV_EVENT_CANCEL, NULL);

    lv_obj_add_event_cb(wifi_screen, [](lv_event_t*){if(s_state==WST_SCANNING)wifi_discovery_stop();exit_password_mode();lv_textarea_set_text(pw_ta,"");}, LV_EVENT_SCREEN_UNLOAD_START, nullptr);
    lv_timer_create(on_refresh, 1000, NULL);
}

void wifi_screen_show()
{
    wifi_screen_create();
    refresh_internet();
    exit_password_mode();
    s_net_count=wifi_discovery_count();
    if (wifi_manager_connection_state()==WifiConnectionState::Connecting){
        s_state=WST_CONNECTING;
    } else if (WiFi.status() == WL_CONNECTED) {
        s_state = WST_CONNECTED;
        lv_obj_clean(list_box);placeholder("Connected. SCAN to change networks.");
    } else if (s_net_count > 0) {
        s_state = WST_LIST;
        show_networks();
    } else {
        s_state = WST_IDLE;
        lv_obj_clean(list_box);
        placeholder("Tap SCAN to begin");
    }
    update_status();
    update_buttons();
    lv_scr_load(wifi_screen);on_refresh(nullptr);
}

bool wifi_screen_is_active()
{
    return wifi_screen&&lv_screen_active() == wifi_screen;
}
