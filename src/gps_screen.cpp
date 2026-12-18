#include "screen_owner.h"
#include "shortcut_registry.h"
#include "edge_navigation.h"
#include "adsb_screen.h"
#include "configuration_screen.h"
#include "gps_manager.h"
#include "gps_aga.h"
#include "keyboard_manager.h"
#include "radio_control_ui.h"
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
#include "gps_history.h"
#include <time.h>
#include <initializer_list>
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
static lv_obj_t *val_fix_age,*val_fix,*val_hdop,*val_accuracy,*val_course,*val_ttff;
static lv_obj_t *details_screen=nullptr,*details_summary=nullptr,*details_stats=nullptr,*aid_label=nullptr;
static lv_obj_t *orbit_label=nullptr,*orbit_status=nullptr;
static bool orbit_save_failed=false;
static lv_obj_t* orbit_diagnostics=nullptr;
static lv_obj_t *history_screen=nullptr,*history_list=nullptr,*history_state=nullptr,*history_toggle=nullptr,*history_clear=nullptr;
static GpsHistoryData displayed_history;
static lv_obj_t *signal_rows[GpsDetails::max_signals]{},*signal_labels[GpsDetails::max_signals]{},*signal_bars[GpsDetails::max_signals]{};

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
    radio_mode_refresh(toggle_sw,RadioKind::Gps);
    lv_label_set_text(status_label,radio_control_status(RadioKind::Gps));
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

static const char* fix_text(const GpsDetails& d,bool location){
    if(!gps_manager_powered())return "Off";
    if(d.fix_known&&!d.quality)return "No fix";
    if(d.fix_known&&d.quality&&d.fix_type==3)return location?"3D fix":"Acquiring";
    if(d.fix_known&&d.quality&&d.fix_type==2)return location?"2D fix":"Acquiring";
    return location?"Fix (type unknown)":"Acquiring";
}
static void refresh_details(){
    if(!details_screen||lv_screen_active()!=details_screen)return;
    const auto d=gps_service_details();const auto stats=gps_service_stats();
    char visible[12]="--",used[12]="--",ttff[24]="--",hdop[16]="--",accuracy[20]="--";
    if(d.visible_valid)snprintf(visible,sizeof(visible),"%u",unsigned(d.visible));
    if(d.fix_known)snprintf(used,sizeof(used),"%u",unsigned(d.used));
    if(d.ttff_ms!=UINT32_MAX)snprintf(ttff,sizeof(ttff),"%.1f s",d.ttff_ms/1000.0);
    if(d.hdop_valid)snprintf(hdop,sizeof(hdop),"%.2f",double(d.hdop));
    if(d.accuracy_valid)snprintf(accuracy,sizeof(accuracy),"%.1f m",double(d.accuracy_m));
    const auto fix=gps_manager_fix();
    lv_label_set_text_fmt(details_summary,"%s | %s\nVisible %s / Used %s\nTTFF %s | HDOP %s\nHorizontal std. dev.: %s",fix_text(d,fix.fresh(millis(),5000)),gps_fix_quality_text(fix.quality(millis())),visible,used,ttff,hdop,accuracy);
    lv_label_set_text_fmt(orbit_label,"Orbit prediction: %s",gps_manager_orbit_enabled()?"ON":"OFF");
    lv_label_set_text(orbit_status,orbit_save_failed?"Could not save preference":gps_manager_orbit_status());
    const auto orbit=gps_manager_orbit_stats();
    char counts[3][12];
    const int values[]={orbit.usable,orbit.before,orbit.matched};
    for(unsigned i=0;i<3;++i){
        if(values[i]<0)snprintf(counts[i],sizeof(counts[i]),"--");
        else snprintf(counts[i],sizeof(counts[i]),"%d",values[i]);
    }
    lv_label_set_text_fmt(orbit_diagnostics,"Prediction: %s%s\nUsable orbits: %s\nPrior session: %s | Matched: %s",
        orbit.activity,orbit.waiting?" (waiting)":"",counts[0],counts[1],counts[2]);
    lv_label_set_text_fmt(aid_label,"Offline aid: %s",gps_manager_aiding_enabled()?"ON":"OFF");
    const auto power=gps_manager_power_stats();
    char nav_ready[24]="--";
    if(power.session_ready)snprintf(nav_ready,sizeof(nav_ready),"%.1f s",power.last_fix_ms/1000.0);
    lv_label_set_text_fmt(details_stats,"Receiver: %s\nNavigation ready: %s\nReceiver uptime: %lu s\nUART bytes: %lu / NMEA: %lu\nBacklog peak: %lu / Saturated: %lu\nNMEA checksum errors: %lu\nParser: %s\nOffline aid: %s",
        gps_manager_receiver_status(),nav_ready,(unsigned long)(d.uptime_ms/1000),(unsigned long)stats.bytes,(unsigned long)stats.sentences,
        (unsigned long)stats.backlog_peak,(unsigned long)stats.saturated_reads,(unsigned long)d.checksum_errors,stats.worker?"Worker":"UI fallback",gps_manager_aiding_status());
    for(unsigned i=0;i<GpsDetails::max_signals;++i){
        if(!gps_manager_powered()||i>=d.signal_count){lv_obj_add_flag(signal_rows[i],LV_OBJ_FLAG_HIDDEN);continue;}
        const auto& s=d.signals[i];lv_obj_clear_flag(signal_rows[i],LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(signal_labels[i],"%s%u  %u",s.talker,unsigned(s.prn),unsigned(s.cn0));
        lv_obj_set_style_bg_color(signal_bars[i],lv_color_hex(s.cn0>=30?0x00cc55:s.cn0>=20?0xeab308:0x64748b),LV_PART_INDICATOR);
        lv_bar_set_value(signal_bars[i],s.cn0,LV_ANIM_OFF);
    }
}
static void refresh_history(){
    if(!history_screen)return;
    displayed_history=gps_history_data();
    const auto& data=displayed_history;
    lv_label_set_text_fmt(history_state,"%s | %u / 10 records\nLocal storage only; not a live fix",gps_history_status(),unsigned(data.count));
    lv_label_set_text(lv_obj_get_child(history_toggle,0),data.enabled?"Disable & clear":"Enable history");
    lv_label_set_text(lv_obj_get_child(history_clear,0),"Clear history");
    lv_obj_clean(history_list);
    for(unsigned i=0;i<data.count;++i){
        const auto& r=data.records[i];
        auto* label=lv_label_create(history_list);lv_obj_set_width(label,lv_pct(100));
        char stamp[32]="UTC unavailable",quality[64]="";
        const time_t t=static_cast<time_t>(r.utc);
        if(int64_t(t)==r.utc){const auto* tm=gmtime(&t);if(tm)strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M UTC",tm);}
        if(r.flags&HistoryAccuracy)snprintf(quality,sizeof(quality)," | %.1f m std dev",double(r.accuracy));
        lv_label_set_text_fmt(label,"%s\n%.6f, %.6f\n%s | %u sats%s",i?"Saved location":"Last known location",r.lat,r.lon,stamp,unsigned(r.satellites),quality);
        auto* b=lv_button_create(history_list);lv_obj_set_width(b,lv_pct(100));
        auto* l=lv_label_create(b);lv_label_set_text(l,"Open on Maps");lv_obj_center(l);
        lv_obj_add_event_cb(b,[](lv_event_t* e){
            unsigned index=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            if(index<displayed_history.count)map_screen_history(displayed_history.records[index].lat,displayed_history.records[index].lon);
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
    }
}
void gps_history_screen_return(){if(history_screen){lv_scr_load(history_screen);refresh_history();}}
static void show_history(){
    if(!history_screen){
        history_screen=owned_screen_create("tool:gps/status","GPS History");lv_obj_set_style_bg_color(history_screen,lv_color_black(),0);
        lv_obj_set_style_text_color(history_screen,lv_color_white(),0);
        lv_obj_set_style_pad_all(history_screen,20,0);lv_obj_set_style_pad_row(history_screen,8,0);
        lv_obj_set_flex_flow(history_screen,LV_FLEX_FLOW_COLUMN);
        auto* title=lv_label_create(history_screen);lv_label_set_text(title,"Location History");
        lv_obj_set_style_text_font(title,&lv_font_montserrat_28,0);
        history_state=lv_label_create(history_screen);lv_obj_set_width(history_state,lv_pct(100));
        auto button=[](const char* name,lv_event_cb_t cb){
            auto* b=lv_button_create(history_screen);lv_obj_set_width(b,lv_pct(100));
            auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);
            lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
        };
        history_toggle=button("Toggle history",[](lv_event_t*){
            if(!gps_history_data().enabled){gps_history_set_enabled(true);refresh_history();return;}
            auto* l=lv_obj_get_child(history_toggle,0);
            if(strcmp(lv_label_get_text(l),"Confirm disable & clear")){lv_label_set_text(l,"Confirm disable & clear");return;}
            gps_history_set_enabled(false);refresh_history();
        });
        history_clear=button("Clear history",[](lv_event_t*){
            auto* l=lv_obj_get_child(history_clear,0);
            if(strcmp(lv_label_get_text(l),"Confirm clear history")){lv_label_set_text(l,"Confirm clear history");return;}
            gps_history_clear();refresh_history();
        });
        button("Refresh",[](lv_event_t*){refresh_history();});
        history_list=lv_obj_create(history_screen);lv_obj_set_width(history_list,lv_pct(100));lv_obj_set_flex_grow(history_list,1);
        lv_obj_set_style_bg_color(history_list,lv_color_black(),0);lv_obj_set_style_text_color(history_list,lv_color_white(),0);
        lv_obj_set_flex_flow(history_list,LV_FLEX_FLOW_COLUMN);lv_obj_set_scroll_dir(history_list,LV_DIR_VER);
    }
    gps_history_screen_return();
}
static lv_obj_t *aga_screen=nullptr,*aga_url=nullptr,*aga_ref=nullptr,*aga_keyboard=nullptr,*aga_status=nullptr,*aga_message=nullptr,*aga_enable=nullptr,*aga_auto=nullptr;
static gps_aga::Config aga_draft;
static void refresh_aga(){
    if(!aga_screen||lv_screen_active()!=aga_screen)return;
    const auto state=gps_aga::stats();
    lv_label_set_text_fmt(aga_status,"%s\n%s\nAccepted: %u  Unconfirmed: %u",state.status,state.injection,state.accepted,state.rejected);
}
static void show_aga(){
    if(!aga_screen){
        aga_screen=owned_screen_create("tool:gps/status","Internet GPS Assistance");
        lv_obj_set_style_bg_color(aga_screen,lv_color_black(),0);lv_obj_set_style_text_color(aga_screen,lv_color_white(),0);
        lv_obj_set_style_pad_all(aga_screen,16,0);lv_obj_set_style_pad_row(aga_screen,8,0);lv_obj_set_flex_flow(aga_screen,LV_FLEX_FLOW_COLUMN);
        auto label=[](const char* text){auto* l=lv_label_create(aga_screen);lv_obj_set_width(l,lv_pct(100));lv_label_set_text(l,text);return l;};
        auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(aga_screen);lv_obj_set_width(b,lv_pct(100));auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;};
        lv_obj_set_style_text_font(label("Internet GPS Assistance"),&lv_font_montserrat_24,0);
        aga_status=label("");
        aga_enable=button("Assistance OFF",[](lv_event_t*){aga_draft.enabled=!aga_draft.enabled;lv_label_set_text(aga_enable,aga_draft.enabled?"Assistance ON":"Assistance OFF");});
        aga_auto=button("Auto refresh OFF",[](lv_event_t*){aga_draft.automatic=!aga_draft.automatic;lv_label_set_text(aga_auto,aga_draft.automatic?"Auto refresh ON":"Auto refresh OFF");});
        label("HTTPS orbit endpoint");
        aga_url=lv_textarea_create(aga_screen);lv_obj_set_width(aga_url,lv_pct(100));lv_textarea_set_one_line(aga_url,true);lv_textarea_set_max_length(aga_url,240);
        button("Use u-blox AssistNow",[](lv_event_t*){lv_textarea_set_text(aga_url,"https://assistnow.services.u-blox.com/GetAssistNowData.ashx");});
        label("Vault API reference (optional)");
        aga_ref=lv_textarea_create(aga_screen);lv_obj_set_width(aga_ref,lv_pct(100));lv_textarea_set_one_line(aga_ref,true);lv_textarea_set_max_length(aga_ref,128);
        aga_message=label("");
        button("Save configuration",[](lv_event_t*){
            snprintf(aga_draft.url,sizeof(aga_draft.url),"%s",lv_textarea_get_text(aga_url));
            snprintf(aga_draft.auth.reference,sizeof(aga_draft.auth.reference),"%s",lv_textarea_get_text(aga_ref));
            lv_label_set_text(aga_message,gps_aga::save(aga_draft)?"Saved; injection on next GPS start":"Invalid endpoint or operation busy");refresh_aga();
        });
        button("Download orbits now",[](lv_event_t*){lv_label_set_text(aga_message,gps_aga::refresh()?"Refresh requested":"Refresh unavailable; check settings, UTC and Wi-Fi");refresh_aga();});
        button("Cancel download",[](lv_event_t*){gps_aga::cancel();});
        lv_obj_set_style_text_font(label("Provider returns raw M10 MGA-ANO frames. Auto refresh uses connected Wi-Fi only. No location is sent. Keep time/position aid enabled."),&lv_font_montserrat_14,0);
        button("Back to GPS Details",[](lv_event_t*){watch_keyboard_hide(aga_keyboard);lv_scr_load(details_screen);refresh_details();});
        aga_keyboard=watch_keyboard_create(aga_screen,KeyboardProfile::Standard);
        lv_obj_add_event_cb(aga_keyboard,[](lv_event_t*){watch_keyboard_hide(aga_keyboard);},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(aga_keyboard,[](lv_event_t*){watch_keyboard_hide(aga_keyboard);},LV_EVENT_CANCEL,nullptr);
        for(auto* field:{aga_url,aga_ref})lv_obj_add_event_cb(field,[](lv_event_t* e){watch_keyboard_show(aga_keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    }
    aga_draft=gps_aga::config();
    lv_textarea_set_text(aga_url,aga_draft.url);lv_textarea_set_text(aga_ref,aga_draft.auth.reference);
    lv_label_set_text(aga_enable,aga_draft.enabled?"Assistance ON":"Assistance OFF");lv_label_set_text(aga_auto,aga_draft.automatic?"Auto refresh ON":"Auto refresh OFF");
    lv_label_set_text(aga_message,"");watch_keyboard_hide(aga_keyboard);lv_scr_load(aga_screen);refresh_aga();
}
static void show_details(){
    if(!details_screen){
        details_screen=owned_screen_create("tool:gps/status","GPS Details");
        lv_obj_set_style_bg_color(details_screen,lv_color_black(),0);
        lv_obj_set_style_text_color(details_screen,lv_color_white(),0);
        lv_obj_set_style_pad_all(details_screen,20,0);
        lv_obj_set_style_pad_row(details_screen,7,0);
        lv_obj_set_flex_flow(details_screen,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scroll_dir(details_screen,LV_DIR_VER);
        auto* heading=lv_label_create(details_screen);lv_label_set_text(heading,"GPS Details");
        lv_obj_set_style_text_font(heading,&lv_font_montserrat_28,0);
        auto* history=lv_button_create(details_screen);lv_obj_set_width(history,lv_pct(100));
        auto* history_label=lv_label_create(history);lv_label_set_text(history_label,"Location History");lv_obj_center(history_label);
        lv_obj_add_event_cb(history,[](lv_event_t*){show_history();},LV_EVENT_CLICKED,nullptr);
        auto* aid=lv_button_create(details_screen);lv_obj_set_width(aid,lv_pct(100));
        aid_label=lv_label_create(aid);lv_obj_center(aid_label);
        lv_obj_add_event_cb(aid,[](lv_event_t*){gps_manager_set_aiding(!gps_manager_aiding_enabled());refresh_details();},LV_EVENT_CLICKED,nullptr);
        auto* online=lv_button_create(details_screen);lv_obj_set_width(online,lv_pct(100));
        auto* online_label=lv_label_create(online);lv_label_set_text(online_label,"Internet GPS Assistance");lv_obj_center(online_label);
        lv_obj_add_event_cb(online,[](lv_event_t*){show_aga();},LV_EVENT_CLICKED,nullptr);
        auto* orbit=lv_button_create(details_screen);lv_obj_set_width(orbit,lv_pct(100));
        orbit_label=lv_label_create(orbit);lv_obj_center(orbit_label);
        orbit_status=lv_label_create(details_screen);lv_obj_set_width(orbit_status,lv_pct(100));
        lv_obj_set_style_text_font(orbit_status,&lv_font_montserrat_14,0);
        lv_obj_add_event_cb(orbit,[](lv_event_t*){
            orbit_save_failed=!gps_manager_set_orbit(!gps_manager_orbit_enabled());
            refresh_details();
        },LV_EVENT_CLICKED,nullptr);
        orbit_diagnostics=lv_label_create(details_screen);lv_obj_set_width(orbit_diagnostics,lv_pct(100));
        lv_obj_set_style_text_font(orbit_diagnostics,&lv_font_montserrat_16,0);
        details_summary=lv_label_create(details_screen);lv_obj_set_width(details_summary,lv_pct(100));
        auto* note=lv_label_create(details_screen);lv_obj_set_width(note,lv_pct(100));
        lv_label_set_text(note,"Signal strength (dB-Hz)\nStrongest 16 reported signals; -- if unavailable");
        lv_obj_set_style_text_font(note,&lv_font_montserrat_14,0);
        for(unsigned i=0;i<GpsDetails::max_signals;++i){
            auto* row=lv_obj_create(details_screen);signal_rows[i]=row;
            lv_obj_set_size(row,lv_pct(100),24);lv_obj_set_style_pad_all(row,0,0);
            lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(row,0,0);
            lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
            auto* label=lv_label_create(row);signal_labels[i]=label;lv_obj_align(label,LV_ALIGN_LEFT_MID,0,0);
            lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
            auto* bar=lv_bar_create(row);signal_bars[i]=bar;lv_obj_set_size(bar,220,12);
            lv_obj_align(bar,LV_ALIGN_RIGHT_MID,0,0);lv_bar_set_range(bar,0,60);
        }
        details_stats=lv_label_create(details_screen);lv_obj_set_width(details_stats,lv_pct(100));
        lv_obj_set_style_text_font(details_stats,&lv_font_montserrat_16,0);
    }
    lv_scr_load(details_screen);refresh_details();
}
// Fires every second via lv_timer; reads TinyGPSPlus fields and updates labels.
static void on_gps_update(lv_timer_t *timer)
{
    char buf[32];
    bool screen_active = gps_screen_is_active();
    refresh_details();refresh_aga();
    if(gps_manager_powered())gps_history_tick();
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
            lv_label_set_text(val_fix,"Off");lv_label_set_text(val_hdop,"--");lv_label_set_text(val_accuracy,"--");lv_label_set_text(val_course,"--");lv_label_set_text(val_ttff,"--");
        }
        return;
    }

    // The time service owns sync policy and timezone selection.
    const auto fix=gps_manager_fix();const auto now=millis();
    if (fix.navigation_ready(now) && gps_fresh(instance.gps.date)
        && gps_fresh(instance.gps.time)) {
        struct tm utc={};
        utc.tm_year=instance.gps.date.year()-1900;utc.tm_mon=instance.gps.date.month()-1;
        utc.tm_mday=instance.gps.date.day();utc.tm_hour=instance.gps.time.hour();
        utc.tm_min=instance.gps.time.minute();utc.tm_sec=instance.gps.time.second();
        timezone_gps_fix(utc,fix.lat,fix.lon);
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

    const auto d=gps_service_details();
    if(d.visible_valid)snprintf(buf,sizeof(buf),"%lu / %u",(unsigned long)sat_count,unsigned(d.visible));
    lv_label_set_text(val_satellites, buf);
    lv_label_set_text_fmt(val_fix,"%s / %s",fix_text(d,fix.fresh(now,5000)),gps_fix_quality_text(fix.quality(now)));
    if(d.hdop_valid)snprintf(buf,sizeof(buf),"%.2f",double(d.hdop));else strcpy(buf,"--");lv_label_set_text(val_hdop,buf);
    if(d.accuracy_valid)snprintf(buf,sizeof(buf),"%.1f m",double(d.accuracy_m));else strcpy(buf,"--");lv_label_set_text(val_accuracy,buf);
    if(d.ttff_ms!=UINT32_MAX)snprintf(buf,sizeof(buf),"%.1f s",d.ttff_ms/1000.0);else strcpy(buf,"--");lv_label_set_text(val_ttff,buf);
    if(gps_fresh(instance.gps.course))snprintf(buf,sizeof(buf),"%.1f deg",instance.gps.course.deg());else strcpy(buf,"--");lv_label_set_text(val_course,buf);

    // Location-derived fields (lat, lng, fix age share the same validity flag)
    if (fix.fresh(now,5000)) {
        snprintf(buf, sizeof(buf), "%.5f", fix.lat);
        lv_label_set_text(val_latitude, buf);
        snprintf(buf, sizeof(buf), "%.5f", fix.lon);
        lv_label_set_text(val_longitude, buf);
        snprintf(buf, sizeof(buf), "%lu ms", (unsigned long)uint32_t(now-fix.fix_ms));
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
    gps_screen = owned_screen_create("GPS","GPS Radio");
    extern void layout_radio_gesture(lv_event_t*);
    lv_obj_add_event_cb(gps_screen,[](lv_event_t* e){if(!from_tools)layout_radio_gesture(e);else if(lv_indev_get_gesture_dir(lv_event_get_indev(e))==LV_DIR_TOP){edge_navigation_consume_gesture(e);gps_tools_back();}},LV_EVENT_GESTURE,nullptr);
    lv_obj_set_style_bg_color(gps_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(gps_screen, 0, LV_PART_MAIN);

    // Title
    lv_obj_t *title = lv_label_create(gps_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, LV_PART_MAIN);
    lv_label_set_text(title, "GPS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

    toggle_sw=radio_mode_selector(gps_screen,RadioKind::Gps);
    lv_obj_set_size(toggle_sw,132,42);
    lv_obj_align(toggle_sw,LV_ALIGN_TOP_MID,-90,72);

    status_label=lv_label_create(gps_screen);
    lv_obj_set_style_text_color(status_label,lv_color_make(0x00,0xAA,0x00),0);
    lv_obj_set_style_text_font(status_label,&lv_font_montserrat_14,0);
    lv_obj_set_width(status_label,190);
    lv_obj_set_style_text_align(status_label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(status_label,LV_ALIGN_TOP_MID,70,80);
    lv_obj_add_event_cb(toggle_sw,[](lv_event_t*){update_status();},LV_EVENT_VALUE_CHANGED,nullptr);
    update_status();

    // Scrollable data panel — occupies the bottom portion of the screen
    lv_obj_t *data_panel = lv_obj_create(gps_screen);
    lv_obj_set_size(data_panel, 350, 205);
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

    make_data_row(data_panel, "Fix", &val_fix);
    make_data_row(data_panel, "Used / Visible", &val_satellites);
    make_data_row(data_panel, "HDOP", &val_hdop);
    make_data_row(data_panel, "Horiz. std dev", &val_accuracy);
    make_data_row(data_panel, "First fix", &val_ttff);
    make_data_row(data_panel, "Latitude",   &val_latitude);
    make_data_row(data_panel, "Longitude",  &val_longitude);
    make_data_row(data_panel, "Date",       &val_date);
    make_data_row(data_panel, "Time",       &val_gps_time);
    make_data_row(data_panel, "Altitude",   &val_altitude);
    make_data_row(data_panel, "Speed",      &val_speed);
    make_data_row(data_panel, "Course",     &val_course);
    make_data_row(data_panel, "Fix Age",    &val_fix_age);

    owners_label=lv_label_create(gps_screen);lv_obj_set_width(owners_label,350);
    lv_obj_set_style_text_color(owners_label,lv_color_white(),0);
    lv_obj_set_style_text_font(owners_label,&lv_font_montserrat_14,0);
    lv_label_set_long_mode(owners_label,LV_LABEL_LONG_DOT);lv_obj_align(owners_label,LV_ALIGN_TOP_MID,0,115);
    auto button=[](const char* name,int x,int y,lv_event_cb_t cb){
        auto* b=lv_button_create(gps_screen);lv_obj_set_size(b,175,45);lv_obj_align(b,LV_ALIGN_TOP_MID,x,y);
        auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
    };
    button("GPS Tools",-90,380,[](lv_event_t*){gps_tools_show();});
    button("GPS Details",90,380,[](lv_event_t*){show_details();});
    update_status();
    lv_timer_create(on_gps_update, 1000, NULL);
}

void gps_screen_show(){screen_owner_set(gps_screen,"GPS","GPS Radio");from_tools=false;update_status();lv_scr_load(gps_screen);}
void gps_tools_show(){if(tool_policy_enabled("GPS")){from_tools=true;tool_folder_show("GPS");}}
void gps_status_tool_show(){if(tool_policy_enabled("tool:gps/status")){screen_owner_set(gps_screen,"tool:gps/status","GPS Status");from_tools=true;update_status();lv_scr_load(gps_screen);}}
void gps_tools_return(){if(from_tools){if(!tool_folder_return("GPS"))tools_screen_show();return;}update_status();lv_scr_load(gps_screen);}
bool gps_tools_back(){if(aga_screen&&lv_screen_active()==aga_screen){watch_keyboard_hide(aga_keyboard);lv_scr_load(details_screen);refresh_details();return true;}if(history_screen&&lv_screen_active()==history_screen){lv_scr_load(details_screen);refresh_details();return true;}if(details_screen&&lv_screen_active()==details_screen){update_status();lv_scr_load(gps_screen);return true;}if(!from_tools||!gps_screen_is_active())return false;if(!tool_folder_return("GPS"))tools_screen_show();return true;}
bool gps_screen_is_active(){return lv_screen_active()==gps_screen;}
bool gps_screen_is_powered(){return gps_manager_powered();}
bool gps_screen_has_lock(){return gps_manager_has_fix();}

void gps_tools_prepare(){from_tools=true;}
