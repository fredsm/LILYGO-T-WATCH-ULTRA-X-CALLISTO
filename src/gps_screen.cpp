#include "shortcut_registry.h"
#include "edge_navigation.h"
#include "adsb_screen.h"
#include "configuration_screen.h"
#include "gps_manager.h"
#include "tool_policy.h"
#include "car_screen.h"
#include "map_screen.h"
#include "gps_navigation_screen.h"
#include "tools_screen.h"
#include "meshtastic.h"
#include "gps_screen.h"
#include <LilyGoLib.h>
#include "timezone.h"
#include "gps_service.h"
#include "status_cache.h"

// Defined in main.cpp
void clock_screen_set_gps_active(bool active);
void clock_screen_set_sat_count(uint32_t count);
static lv_obj_t *gps_screen;
static lv_obj_t *toggle_sw;
static lv_obj_t *status_label;

static lv_obj_t *val_satellites;
static lv_obj_t *val_latitude;
static lv_obj_t *val_longitude;
static lv_obj_t *val_date;
static lv_obj_t *val_gps_time;
static lv_obj_t *val_altitude;
static lv_obj_t *val_speed;
static lv_obj_t *val_fix_age;

static bool gps_powered = false; // previous rail state for RTC sync
static bool from_tools=false;
static lv_obj_t* owners_label=nullptr;

// TinyGPSPlus has no reset; after a power cycle it keeps the previous session's
// values with isValid()==true until fresh NMEA overwrites them (a cold restart
// can take 30s+). Gate on commit age so stale data reads as "no fix" — this also
// stops the RTC being re-synced to the last session's timestamp. GPS streams
// ~1 Hz, so a live element is updated well within this window.
static const uint32_t GPS_FRESH_MS = 5000;

template <typename T>
static bool gps_fresh(const T &elem)
{
    return elem.isValid() && elem.age() < GPS_FRESH_MS;
}

static void update_status(){
    const bool on=gps_manager_powered();
    gps_powered=on;
    if(!toggle_sw)return;
    if(on)lv_obj_add_state(toggle_sw,LV_STATE_CHECKED);else lv_obj_clear_state(toggle_sw,LV_STATE_CHECKED);
    lv_label_set_text(status_label,on?"Radio: ON":"Radio: OFF");
    if(owners_label){
        char buf[120]="Owners: ";size_t n=strlen(buf);
        for(unsigned i=0;i<unsigned(GpsClient::Count);i++)if(gps_manager_has_owner(GpsClient(i))){
            int w=snprintf(buf+n,sizeof(buf)-n,"%s%s",n>8?", ":"",gps_manager_client_name(GpsClient(i)));
            if(w<0||size_t(w)>=sizeof(buf)-n)break;n+=w;
        }
        if(n==8)strcpy(buf+n,"None");
        lv_label_set_text(owners_label,buf);
    }
}
static void on_toggle(lv_event_t*){
    if(lv_obj_has_state(toggle_sw,LV_STATE_CHECKED))gps_screen_power_on();
    else gps_screen_power_off();
}
void gps_screen_power_on(){gps_manager_acquire(GpsClient::Manual);update_status();}
void gps_screen_power_off(){
    // Explicit global OFF also cancels position sharing; no silent re-acquire.
    gps_track_stop();
    if(gps_manager_has_owner(GpsClient::Adsb))adsb_screen_stop();
    configuration_screen_stop_location_sharing();
    gps_manager_force_off();update_status();
}

// Creates one key/value row in the scrollable data panel.
// The value label pointer is written to *val_out for later updates.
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

// Fires every second via lv_timer; reads TinyGPSPlus fields and updates labels.
static void on_gps_update(lv_timer_t *timer)
{
    char buf[32];
    bool screen_active = gps_screen_is_active();
    if(screen_active||gps_powered!=gps_manager_powered())update_status();

    // GPS off path. Push 0 sats to the home indicator so the badge clears
    // even if the user toggled GPS off from this screen and immediately
    // went back home; only refresh the (hidden) labels when the screen
    // is actually loaded, since those are LVGL-cost-only.
    if (!gps_powered) {
        clock_screen_set_sat_count(0);
        if (screen_active) {
            lv_label_set_text(val_satellites, "--");
            lv_label_set_text(val_latitude,   "--");
            lv_label_set_text(val_longitude,  "--");
            lv_label_set_text(val_date,       "--");
            lv_label_set_text(val_gps_time,   "--");
            lv_label_set_text(val_altitude,   "--");
            lv_label_set_text(val_speed,      "--");
            lv_label_set_text(val_fix_age,    "--");
        }
        return;
    }

    // The time service owns sync policy and timezone selection.
    if (gps_fresh(instance.gps.location) && gps_fresh(instance.gps.date)
        && gps_fresh(instance.gps.time) && gps_fresh(instance.gps.satellites)
        && instance.gps.satellites.value() >= 4) {
        struct tm utc={};
        utc.tm_year=instance.gps.date.year()-1900;utc.tm_mon=instance.gps.date.month()-1;
        utc.tm_mday=instance.gps.date.day();utc.tm_hour=instance.gps.time.hour();
        utc.tm_min=instance.gps.time.minute();utc.tm_sec=instance.gps.time.second();
        timezone_gps_fix(utc,instance.gps.location.lat(),instance.gps.location.lng());
    }

    // Satellite count - push to the home-screen status indicator every
    // tick regardless of which screen is loaded. Without this, the home
    // badge only updated while the GPS screen itself was open.
    uint32_t sat_count = 0;
    if (gps_fresh(instance.gps.satellites)) {
        sat_count = instance.gps.satellites.value();
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)sat_count);
    } else {
        strcpy(buf, "--");
    }
    clock_screen_set_sat_count(sat_count);

    // From here down: pure GPS-screen UI labels. ~7 lv_label_set_text
    // calls per second + several gps.* field reads - skip when the user
    // isn't looking at this screen.
    if (!screen_active) return;

    lv_label_set_text(val_satellites, buf);

    // Location-derived fields (lat, lng, fix age share the same validity flag)
    if (gps_fresh(instance.gps.location)) {
        snprintf(buf, sizeof(buf), "%.5f", instance.gps.location.lat());
        lv_label_set_text(val_latitude, buf);
        snprintf(buf, sizeof(buf), "%.5f", instance.gps.location.lng());
        lv_label_set_text(val_longitude, buf);
        snprintf(buf, sizeof(buf), "%lu ms", instance.gps.location.age());
        lv_label_set_text(val_fix_age, buf);
    } else {
        lv_label_set_text(val_latitude,  "--");
        lv_label_set_text(val_longitude, "--");
        lv_label_set_text(val_fix_age,   "--");
    }

    // Date
    if (gps_fresh(instance.gps.date))
        snprintf(buf, sizeof(buf), "%04u-%02u-%02u",
            instance.gps.date.year(), instance.gps.date.month(), instance.gps.date.day());
    else
        strcpy(buf, "--");
    lv_label_set_text(val_date, buf);

    // Time (UTC)
    if (gps_fresh(instance.gps.time))
        snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
            instance.gps.time.hour(), instance.gps.time.minute(), instance.gps.time.second());
    else
        strcpy(buf, "--");
    lv_label_set_text(val_gps_time, buf);

    // Altitude
    if (gps_fresh(instance.gps.altitude))
        snprintf(buf, sizeof(buf), "%.1f m", instance.gps.altitude.meters());
    else
        strcpy(buf, "--");
    lv_label_set_text(val_altitude, buf);

    // Speed
    if (gps_fresh(instance.gps.speed))
        snprintf(buf, sizeof(buf), "%.1f km/h", instance.gps.speed.kmph());
    else
        strcpy(buf, "--");
    lv_label_set_text(val_speed, buf);
}

void gps_screen_create()
{
    gps_screen = lv_obj_create(NULL);
    extern void layout_radio_gesture(lv_event_t*);
    lv_obj_add_event_cb(gps_screen,[](lv_event_t* e){if(!from_tools)layout_radio_gesture(e);else if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP){edge_navigation_consume_gesture(e);gps_tools_back();}},LV_EVENT_GESTURE,nullptr);
    lv_obj_set_style_bg_color(gps_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(gps_screen, 0, LV_PART_MAIN);

    // Title
    lv_obj_t *title = lv_label_create(gps_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_label_set_text(title, "GPS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 5);

    // Power toggle (left of center)
    toggle_sw = lv_switch_create(gps_screen);
    lv_obj_set_size(toggle_sw, 100, 50);
    lv_obj_set_style_bg_color(toggle_sw, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(toggle_sw, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_add_event_cb(toggle_sw, on_toggle, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_align(toggle_sw, LV_ALIGN_TOP_MID, -90, 72);

    // Status label (right of toggle, vertically centred with it)
    status_label = lv_label_create(gps_screen);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 60, 87);
    update_status();

    // Scrollable data panel — occupies the bottom portion of the screen
    lv_obj_t *data_panel = lv_obj_create(gps_screen);
    lv_obj_set_size(data_panel, 380, 205);
    lv_obj_align(data_panel, LV_ALIGN_TOP_MID, 0, 135);
    lv_obj_set_style_bg_color(data_panel, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(data_panel, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(data_panel, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(data_panel, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(data_panel, 0, LV_PART_MAIN);
    lv_obj_set_scroll_dir(data_panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(data_panel, LV_SCROLLBAR_MODE_AUTO);
    // Flex column layout stacks rows and handles overflow scrolling
    lv_obj_set_layout(data_panel, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(data_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(data_panel, 0, LV_PART_MAIN);

    make_data_row(data_panel, "Satellites", &val_satellites);
    make_data_row(data_panel, "Latitude",   &val_latitude);
    make_data_row(data_panel, "Longitude",  &val_longitude);
    make_data_row(data_panel, "Date",       &val_date);
    make_data_row(data_panel, "Time",       &val_gps_time);
    make_data_row(data_panel, "Altitude",   &val_altitude);
    make_data_row(data_panel, "Speed",      &val_speed);
    make_data_row(data_panel, "Fix Age",    &val_fix_age);

    owners_label=lv_label_create(gps_screen);lv_obj_set_width(owners_label,350);
    lv_obj_set_style_text_color(owners_label,lv_color_white(),0);
    lv_obj_set_style_text_font(owners_label,&lv_font_montserrat_14,0);
    lv_label_set_long_mode(owners_label,LV_LABEL_LONG_DOT);lv_obj_align(owners_label,LV_ALIGN_TOP_MID,0,115);
    auto button=[](const char* name,int x,int y,lv_event_cb_t cb){
        auto* b=lv_button_create(gps_screen);lv_obj_set_size(b,175,45);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);
        auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
    };
    button("GPS Tools",0,380,[](lv_event_t*){gps_tools_show();});
    update_status();
    lv_timer_create(on_gps_update, 1000, NULL);
}

void gps_screen_show(){from_tools=false;update_status();lv_scr_load(gps_screen);}
void gps_tools_show(){if(tool_policy_enabled("GPS")){from_tools=true;tool_folder_show("GPS");}}
void gps_status_tool_show(){if(tool_policy_enabled("tool:gps/status")){from_tools=true;update_status();lv_scr_load(gps_screen);}}
void gps_tools_return(){if(from_tools){if(!tool_folder_show("GPS"))tools_screen_show();return;}update_status();lv_scr_load(gps_screen);}
bool gps_tools_back(){if(!from_tools||!gps_screen_is_active())return false;if(!tool_folder_show("GPS"))tools_screen_show();return true;}
bool gps_screen_is_active(){return lv_screen_active()==gps_screen;}
bool gps_screen_is_powered(){return gps_manager_powered();}
bool gps_screen_has_lock(){return gps_manager_has_fix();}

void gps_tools_prepare(){from_tools=true;}
