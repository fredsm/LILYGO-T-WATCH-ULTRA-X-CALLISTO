#include "screen_owner.h"
#include "shortcut_registry.h"
#include "edge_navigation.h"
#include "adsb_screen.h"
#include "configuration_screen.h"
#include "gps_manager.h"
#include "gps_aga.h"
#include "gps_aga_protocol.h"
#include "gps_dbd.h"
#include "gps_external.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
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
#include "storage_manager.h"
#include <atomic>
#include <cstdlib>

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
static lv_obj_t *backup_label=nullptr;
static bool backup_save_failed=false;
static bool orbit_save_failed=false;
static lv_obj_t* orbit_diagnostics=nullptr;
static lv_obj_t* aid_diagnostics=nullptr;
static lv_obj_t* receiver_information=nullptr;
static lv_obj_t* registration_status=nullptr;
enum class RegistrationExport:uint8_t {Idle,Waiting,Unavailable,Pending,Saved,Failed};
static std::atomic<RegistrationExport> registration_export{RegistrationExport::Idle};
static void export_registration(){
    if(registration_export.load()==RegistrationExport::Pending||!tool_policy_enabled("tool:gps/status")||pin_lock_active())return;
    constexpr unsigned cap=gps_orbit::RegistrationFrames::json_capacity;
    auto* data=static_cast<char*>(storage_allocate(cap));
    if(!data){registration_export=RegistrationExport::Unavailable;return;}
    unsigned size=0;
    if(!gps_service_registration_json(data,cap,size)){
        std::free(data);registration_export=RegistrationExport::Waiting;return;
    }
    registration_export=RegistrationExport::Pending;
    if(!storage_submit_sensitive_replace_completion("/gps-assistnow-registration.json",data,size,storage_stats().media_generation,
        [](bool ok){registration_export=ok?RegistrationExport::Saved:RegistrationExport::Failed;}))registration_export=RegistrationExport::Unavailable;
}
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
    const auto fix=gps_manager_internal_fix();
    lv_label_set_text_fmt(details_summary,"%s | %s\nVisible %s / Used %s\nTTFF %s | HDOP %s\nHorizontal std. dev.: %s",fix_text(d,fix.fresh(millis(),5000)),gps_fix_quality_text(fix.quality(millis())),visible,used,ttff,hdop,accuracy);
    lv_label_set_text_fmt(orbit_label,"Orbit prediction: %s",gps_manager_orbit_enabled()?"ON":"OFF");
    lv_label_set_text(orbit_status,orbit_save_failed?"Could not save preference":gps_manager_orbit_status());
    lv_label_set_text_fmt(backup_label,"Receiver backup: %s%s",gps_dbd::enabled()?"ON":"OFF",backup_save_failed?" (save failed)":"");
    const auto orbit=gps_manager_orbit_stats();
    char counts[4][12];
    const int values[]={orbit.usable,orbit.before,orbit.matched,orbit.startup};
    for(unsigned i=0;i<4;++i){
        if(values[i]<0)snprintf(counts[i],sizeof(counts[i]),"--");
        else snprintf(counts[i],sizeof(counts[i]),"%d",values[i]);
    }
    GpsAidTime trusted;char utc_status[72]="Untrusted / unavailable";
    if(timezone_gps_time(trusted))snprintf(utc_status,sizeof(utc_status),"%s%s, %lu min, +/- %u s",
        trusted.source==TimeSource::Gps?"GPS":"NTP",trusted.restored?" (restored)":trusted.persisted?"":" (RAM)",
        (unsigned long)(trusted.age/60),unsigned(trusted.uncertainty));
    lv_label_set_text_fmt(orbit_diagnostics,"Prediction: %s%s\nUsable orbits: %s | Startup: %s\nPrior%s: %s | Overlap: %s\nReceiver identity: %s\nAid UTC: %s\nReceiver backup: %s",
        orbit.activity,orbit.waiting?" (waiting)":"",counts[0],counts[3],orbit.prior_from_boot?" (boot)":orbit.before>=0&&!orbit.prior_saved?" (RAM)":"",counts[1],counts[2],orbit.identity,utc_status,gps_dbd::status());
    const auto aid=gps_manager_aid_stats();const auto backup=gps_dbd::stats();const auto internet=gps_aga::stats();
    char time_error[16]="--",position_age[16]="--",position_error[16]="--",backup_age[16]="--";
    if(aid.time_error_seconds)snprintf(time_error,sizeof(time_error),"%u s",unsigned(aid.time_error_seconds));
    if(aid.position_age_seconds>=0)snprintf(position_age,sizeof(position_age),"%u s",unsigned(aid.position_age_seconds));
    if(aid.position_error_cm)snprintf(position_error,sizeof(position_error),"%lu m",(unsigned long)(aid.position_error_cm/100));
    if(backup.age_seconds>=0)snprintf(backup_age,sizeof(backup_age),"%u min",unsigned(backup.age_seconds/60));
    lv_label_set_text_fmt(aid_diagnostics,"Time aid: %s | +/- %s\nPosition aid: %s\nAge: %s | +/- %s\nBackup age at read: %s\nDBD ACKs: %u/%u | Captured: %u\nInternet: %s\nToday's frames: %u\nAccepted: %u | Retained: %u\nRejected: %u | No ACK: %u",
        aid.time,time_error,aid.position,position_age,position_error,backup_age,backup.accepted,backup.expected,backup.captured,
        internet.injection,internet.today_frames,internet.accepted,internet.retained,internet.rejected,internet.unconfirmed);
    const auto receiver=gps_service_observation();
    char uid[13]="--";
    if(receiver.identity.verified&2){
        constexpr char hex[]="0123456789ABCDEF";
        for(unsigned i=0;i<6;++i){uid[2*i]=hex[receiver.identity.uid[i]>>4];uid[2*i+1]=hex[receiver.identity.uid[i]&15];}
        uid[12]=0;
    }
    const auto value=[](const char* s){return *s?s:"--";};
    lv_label_set_text_fmt(receiver_information,"Receiver information\nModel: %s\nHardware: %s\nSoftware: %s\nFirmware: %s\nProtocol: %s\nChip ID: %s",
        value(receiver.version.model),value(receiver.version.hardware),value(receiver.version.software),
        value(receiver.version.firmware),value(receiver.version.protocol),uid);
    const char* export_status="Exports receiver ID and version messages to SD; no token included.";
    switch(registration_export.load()){
        case RegistrationExport::Waiting:export_status="Receiver messages not ready. Start internal GPS and retry.";break;
        case RegistrationExport::Unavailable:export_status="SD or memory unavailable. Retry.";break;
        case RegistrationExport::Pending:export_status="Saving registration file...";break;
        case RegistrationExport::Saved:export_status="Saved /gps-assistnow-registration.json";break;
        case RegistrationExport::Failed:export_status="Registration export failed. Retry.";break;
        default:break;
    }
    lv_label_set_text(registration_status,export_status);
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
    lv_label_set_text_fmt(history_state,"%s | %u saved\nLast-known location; not a live fix",gps_history_status(),unsigned(data.count));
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
static bool aga_draft_ready=false;
static void refresh_aga(){
    if(!aga_screen||lv_screen_active()!=aga_screen)return;
    const auto state=gps_aga::stats();
    char quota[16]="--";if(state.requests_today>=0)snprintf(quota,sizeof(quota),"%d/2",state.requests_today);
    lv_label_set_text_fmt(aga_status,"%s\n%s\nCache: %u B | Today: %u\nAccepted: %u | Retained: %u\nRejected: %u | No ACK: %u\nu-blox requests today: %s",state.status,state.injection,state.cache_bytes,state.today_frames,state.accepted,state.retained,state.rejected,state.unconfirmed,quota);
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
 button("Use u-blox AssistNow",[](lv_event_t*){lv_textarea_set_text(aga_url,gps_aga::assistnow_url);if(!lv_textarea_get_text(aga_ref)[0])lv_textarea_set_text(aga_ref,gps_aga::assistnow_reference);});
        label("Vault API reference (required for u-blox; not the Chipcode)");
        aga_ref=lv_textarea_create(aga_screen);lv_obj_set_width(aga_ref,lv_pct(100));lv_textarea_set_one_line(aga_ref,true);lv_textarea_set_max_length(aga_ref,128);
        aga_message=label("");
        button("Save configuration",[](lv_event_t*){
            if(!aga_draft_ready){lv_label_set_text(aga_message,"Settings not loaded; reopen this page to retry");return;}
            snprintf(aga_draft.url,sizeof(aga_draft.url),"%s",lv_textarea_get_text(aga_url));
            snprintf(aga_draft.auth.reference,sizeof(aga_draft.auth.reference),"%s",lv_textarea_get_text(aga_ref));
            gps_aga::save(aga_draft);lv_label_set_text(aga_message,gps_aga::save_status());refresh_aga();
        });
        button("Download orbits now",[](lv_event_t*){lv_label_set_text(aga_message,gps_aga::refresh()?"Refresh requested":"Refresh not started; see status above");refresh_aga();});
        button("Cancel download",[](lv_event_t*){gps_aga::cancel();});
        lv_obj_set_style_text_font(label("Raw M10 MGA-ANO only. u-blox: GPS, Galileo, GLONASS; 3 days, max 2 requests/day. Auto refresh uses connected Wi-Fi. No location is sent. Enable Offline aid for injection."),&lv_font_montserrat_14,0);
        button("Back to GPS Details",[](lv_event_t*){watch_keyboard_hide(aga_keyboard);lv_scr_load(details_screen);refresh_details();});
        aga_keyboard=watch_keyboard_create(aga_screen,KeyboardProfile::Standard);
        lv_obj_add_event_cb(aga_keyboard,[](lv_event_t*){watch_keyboard_hide(aga_keyboard);},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(aga_keyboard,[](lv_event_t*){watch_keyboard_hide(aga_keyboard);},LV_EVENT_CANCEL,nullptr);
        for(auto* field:{aga_url,aga_ref})lv_obj_add_event_cb(field,[](lv_event_t* e){watch_keyboard_show(aga_keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    }
    aga_draft=gps_aga::config();
    aga_draft_ready=gps_aga::settings_ready();
    lv_textarea_set_text(aga_url,aga_draft.url);lv_textarea_set_text(aga_ref,aga_draft.auth.reference);
    lv_label_set_text(aga_enable,aga_draft.enabled?"Assistance ON":"Assistance OFF");lv_label_set_text(aga_auto,aga_draft.automatic?"Auto refresh ON":"Auto refresh OFF");
    lv_label_set_text(aga_message,aga_draft_ready?"":gps_aga::save_status());watch_keyboard_hide(aga_keyboard);lv_scr_load(aga_screen);refresh_aga();
}
static lv_obj_t *egp_screen=nullptr,*egp_url=nullptr,*egp_ref=nullptr,*egp_keyboard=nullptr,*egp_mode=nullptr,*egp_format=nullptr,*egp_interval=nullptr,*egp_timeout=nullptr,*egp_age=nullptr,*egp_assist=nullptr,*egp_status=nullptr,*egp_message=nullptr;
static gps_external::Config egp_draft;
static bool egp_draft_ready=false;
static const uint8_t egp_intervals[]={1,2,5,10,15,30,60},egp_timeouts[]={1,3,5,10,15},egp_ages[]={5,10,30,60,120};
template<size_t N> static unsigned egp_index(const uint8_t (&values)[N],uint8_t v,unsigned fallback){
    for(unsigned i=0;i<N;++i)if(values[i]==v)return i;return fallback;
}
static void refresh_egp(){
    if(!egp_screen||lv_screen_active()!=egp_screen)return;
    const auto state=gps_external::stats();const auto fix=gps_manager_fix();char age[24]="--";
    if(state.age_ms!=UINT32_MAX)snprintf(age,sizeof(age),"%lu s",(unsigned long)(state.age_ms/1000));
    lv_label_set_text_fmt(egp_status,"%s\nActive: %s | Age: %s\nPolls %lu | OK %lu | Failed %lu",state.status,
        !fix.navigation_ready(millis())?"None":fix.external?"External":"Internal",age,
        (unsigned long)state.polls,(unsigned long)state.accepted,(unsigned long)state.failures);
}
static void show_egp(){
    if(!egp_screen){
        egp_screen=owned_screen_create("tool:gps/status","External GPS Provider");
        lv_obj_add_event_cb(egp_screen,[](lv_event_t*){gps_external::set_editing(true);},LV_EVENT_SCREEN_LOADED,nullptr);
        lv_obj_add_event_cb(egp_screen,[](lv_event_t*){gps_external::set_editing(false);},LV_EVENT_SCREEN_UNLOADED,nullptr);
        lv_obj_set_style_bg_color(egp_screen,lv_color_black(),0);lv_obj_set_style_text_color(egp_screen,lv_color_white(),0);
        lv_obj_set_style_pad_all(egp_screen,16,0);lv_obj_set_style_pad_row(egp_screen,8,0);lv_obj_set_flex_flow(egp_screen,LV_FLEX_FLOW_COLUMN);
        auto label=[](const char* text){auto* l=lv_label_create(egp_screen);lv_obj_set_width(l,lv_pct(100));lv_label_set_text(l,text);return l;};
        auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(egp_screen);lv_obj_set_width(b,lv_pct(100));auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;};
        auto dropdown=[](const char* options){auto* d=lv_dropdown_create(egp_screen);lv_obj_set_width(d,lv_pct(100));lv_dropdown_set_options(d,options);return d;};
        lv_obj_set_style_text_font(label("Location Provider"),&lv_font_montserrat_24,0);
        egp_status=label("");
        label("Location source");egp_mode=dropdown("Internal\nExternal\nHybrid");
        label("Provider URL");egp_url=lv_textarea_create(egp_screen);lv_obj_set_width(egp_url,lv_pct(100));lv_textarea_set_one_line(egp_url,true);lv_textarea_set_max_length(egp_url,240);
        label("Response format");egp_format=dropdown("CALLISTO JSON\nNMEA 0183");
        label("Polling interval (seconds)");egp_interval=dropdown("1\n2\n5\n10\n15\n30\n60");
        label("Timeout (seconds)");egp_timeout=dropdown("1\n3\n5\n10\n15");
        label("Maximum location age (seconds)");egp_age=dropdown("5\n10\n30\n60\n120");
        label("Vault API reference (optional HTTPS)");egp_ref=lv_textarea_create(egp_screen);lv_obj_set_width(egp_ref,lv_pct(100));lv_textarea_set_one_line(egp_ref,true);lv_textarea_set_max_length(egp_ref,128);
        egp_assist=button("Assist internal GPS: OFF",[](lv_event_t*){egp_draft.assist=!egp_draft.assist;lv_label_set_text(egp_assist,egp_draft.assist?"Assist internal GPS: ON":"Assist internal GPS: OFF");});
        egp_message=label("");
        button("Save configuration",[](lv_event_t*){
            if(!egp_draft_ready){lv_label_set_text(egp_message,"Settings not loaded; reopen this page to retry");return;}
            egp_draft.mode=gps_external::Mode(lv_dropdown_get_selected(egp_mode));egp_draft.format=gps_external::Format(lv_dropdown_get_selected(egp_format));
            egp_draft.interval_s=egp_intervals[lv_dropdown_get_selected(egp_interval)];egp_draft.timeout_s=egp_timeouts[lv_dropdown_get_selected(egp_timeout)];egp_draft.max_age_s=egp_ages[lv_dropdown_get_selected(egp_age)];
            snprintf(egp_draft.url,sizeof(egp_draft.url),"%s",lv_textarea_get_text(egp_url));snprintf(egp_draft.auth.reference,sizeof(egp_draft.auth.reference),"%s",lv_textarea_get_text(egp_ref));
            lv_label_set_text(egp_message,gps_external::save(egp_draft)?"Configuration saved in internal flash":"Save failed; check settings, storage or active polling");refresh_egp();
        });
        button("Test saved provider",[](lv_event_t*){lv_label_set_text(egp_message,gps_external::test()?"Testing...":"Test unavailable; check GPS, Wi-Fi and Vault");refresh_egp();});
        button("Cancel request",[](lv_event_t*){gps_external::cancel();});
        lv_obj_set_style_text_font(label("Connect Wi-Fi before polling. Local HTTP has no encryption; use HTTPS for credentials. Hybrid uses internal GPS when ready."),&lv_font_montserrat_14,0);
        button("Back to GPS Details",[](lv_event_t*){watch_keyboard_hide(egp_keyboard);lv_scr_load(details_screen);refresh_details();});
        egp_keyboard=watch_keyboard_create(egp_screen,KeyboardProfile::Standard);
        lv_obj_add_event_cb(egp_keyboard,[](lv_event_t*){watch_keyboard_hide(egp_keyboard);},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(egp_keyboard,[](lv_event_t*){watch_keyboard_hide(egp_keyboard);},LV_EVENT_CANCEL,nullptr);
        for(auto* field:{egp_url,egp_ref})lv_obj_add_event_cb(field,[](lv_event_t* e){watch_keyboard_show(egp_keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    }
    egp_draft=gps_external::config();egp_draft_ready=gps_external::settings_ready();lv_dropdown_set_selected(egp_mode,unsigned(egp_draft.mode));lv_dropdown_set_selected(egp_format,unsigned(egp_draft.format));
    lv_dropdown_set_selected(egp_interval,egp_index(egp_intervals,egp_draft.interval_s,2));lv_dropdown_set_selected(egp_timeout,egp_index(egp_timeouts,egp_draft.timeout_s,1));lv_dropdown_set_selected(egp_age,egp_index(egp_ages,egp_draft.max_age_s,2));
    lv_textarea_set_text(egp_url,egp_draft.url);lv_textarea_set_text(egp_ref,egp_draft.auth.reference);lv_label_set_text(egp_assist,egp_draft.assist?"Assist internal GPS: ON":"Assist internal GPS: OFF");
    lv_label_set_text(egp_message,egp_draft_ready?"":"Settings unavailable; reopen to retry");watch_keyboard_hide(egp_keyboard);lv_scr_load(egp_screen);refresh_egp();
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
        auto* external=lv_button_create(details_screen);lv_obj_set_width(external,lv_pct(100));
        auto* external_label=lv_label_create(external);lv_label_set_text(external_label,"Location Provider");lv_obj_center(external_label);
        lv_obj_add_event_cb(external,[](lv_event_t*){show_egp();},LV_EVENT_CLICKED,nullptr);
        auto* orbit=lv_button_create(details_screen);lv_obj_set_width(orbit,lv_pct(100));
        orbit_label=lv_label_create(orbit);lv_obj_center(orbit_label);
        orbit_status=lv_label_create(details_screen);lv_obj_set_width(orbit_status,lv_pct(100));
        lv_obj_set_style_text_font(orbit_status,&lv_font_montserrat_14,0);
        lv_obj_add_event_cb(orbit,[](lv_event_t*){
            orbit_save_failed=!gps_manager_set_orbit(!gps_manager_orbit_enabled());
            refresh_details();
        },LV_EVENT_CLICKED,nullptr);
        auto* backup=lv_button_create(details_screen);lv_obj_set_width(backup,lv_pct(100));
        backup_label=lv_label_create(backup);lv_obj_center(backup_label);
        lv_obj_add_event_cb(backup,[](lv_event_t*){
            backup_save_failed=!gps_dbd::set_enabled(!gps_dbd::enabled());refresh_details();
        },LV_EVENT_CLICKED,nullptr);
        orbit_diagnostics=lv_label_create(details_screen);lv_obj_set_width(orbit_diagnostics,lv_pct(100));
        lv_obj_set_style_text_font(orbit_diagnostics,&lv_font_montserrat_16,0);
        aid_diagnostics=lv_label_create(details_screen);lv_obj_set_width(aid_diagnostics,lv_pct(100));
        lv_obj_set_style_text_font(aid_diagnostics,&lv_font_montserrat_16,0);
        receiver_information=lv_label_create(details_screen);lv_obj_set_width(receiver_information,lv_pct(100));
        lv_obj_set_style_text_font(receiver_information,&lv_font_montserrat_16,0);
        auto* registration_button=lv_button_create(details_screen);lv_obj_set_width(registration_button,lv_pct(100));
        auto* registration_label=lv_label_create(registration_button);lv_label_set_text(registration_label,"Export AssistNow registration");lv_obj_center(registration_label);
        lv_obj_add_event_cb(registration_button,[](lv_event_t*){export_registration();refresh_details();},LV_EVENT_CLICKED,nullptr);
        registration_status=lv_label_create(details_screen);lv_obj_set_width(registration_status,lv_pct(100));
        lv_obj_set_style_text_font(registration_status,&lv_font_montserrat_14,0);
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
    refresh_details();refresh_aga();refresh_egp();
    const bool status_demand=(screen_active||lv_screen_active()==details_screen)&&gps_external::mode()!=gps_external::Mode::Internal&&
        !power_screen_off()&&!power_screen_locked()&&!pin_lock_active();
    if(status_demand&&!gps_manager_has_owner(GpsClient::Status))gps_manager_acquire(GpsClient::Status);
    else if(!status_demand&&gps_manager_has_owner(GpsClient::Status))gps_manager_release(GpsClient::Status);
    if(gps_manager_powered())gps_history_tick();
    if(screen_active||gps_powered!=gps_manager_powered())update_status();

    // GPS off path. Push 0 sats to the home indicator so the badge clears
    // even if the user toggled GPS off from this screen and immediately
    // went back home; only refresh the (hidden) labels when the screen
    // is actually loaded, since those are LVGL-cost-only.
    const auto selected=gps_manager_fix();
    if(screen_active&&selected.external&&selected.navigation_ready(millis())){
        lv_label_set_text(val_fix,"External GPS");lv_label_set_text(val_satellites,"--");
        snprintf(buf,sizeof(buf),"%.5f",selected.lat);lv_label_set_text(val_latitude,buf);
        snprintf(buf,sizeof(buf),"%.5f",selected.lon);lv_label_set_text(val_longitude,buf);
        snprintf(buf,sizeof(buf),"%lu ms",(unsigned long)(millis()-selected.fix_ms));lv_label_set_text(val_fix_age,buf);
        if(selected.accuracy_valid)snprintf(buf,sizeof(buf),"%.1f m",double(selected.accuracy_m));else strcpy(buf,"--");lv_label_set_text(val_accuracy,buf);
        if(selected.altitude_valid)snprintf(buf,sizeof(buf),"%.1f m",selected.altitude_m);else strcpy(buf,"--");lv_label_set_text(val_altitude,buf);
        if(selected.speed_valid)snprintf(buf,sizeof(buf),"%.1f km/h",selected.speed_kmph);else strcpy(buf,"--");lv_label_set_text(val_speed,buf);
        if(selected.course_valid)snprintf(buf,sizeof(buf),"%.1f deg",selected.course_deg);else strcpy(buf,"--");lv_label_set_text(val_course,buf);
        lv_label_set_text(val_hdop,"--");lv_label_set_text(val_ttff,"--");lv_label_set_text(val_date,"--");lv_label_set_text(val_gps_time,"--");
        // Do not skip the native UTC synchronization below.
        screen_active=false;
    }else if(screen_active&&gps_external::mode()==gps_external::Mode::External){
        lv_label_set_text(val_fix,"External GPS waiting");
        for(auto* l:{val_satellites,val_latitude,val_longitude,val_date,val_gps_time,val_altitude,val_speed,val_fix_age,val_hdop,val_accuracy,val_course,val_ttff})lv_label_set_text(l,"--");
        screen_active=false;
    }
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
    const auto fix=gps_manager_internal_fix();const auto now=millis();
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
    lv_obj_add_event_cb(gps_screen,[](lv_event_t* e){if(!from_tools)layout_radio_gesture(e);},LV_EVENT_GESTURE,nullptr);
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
bool gps_tools_back(){if(egp_screen&&lv_screen_active()==egp_screen){watch_keyboard_hide(egp_keyboard);lv_scr_load(details_screen);refresh_details();return true;}if(aga_screen&&lv_screen_active()==aga_screen){watch_keyboard_hide(aga_keyboard);lv_scr_load(details_screen);refresh_details();return true;}if(history_screen&&lv_screen_active()==history_screen){lv_scr_load(details_screen);refresh_details();return true;}if(details_screen&&lv_screen_active()==details_screen){update_status();lv_scr_load(gps_screen);return true;}if(!from_tools||!gps_screen_is_active())return false;if(!tool_folder_return("GPS"))tools_screen_show();return true;}
bool gps_screen_is_active(){return lv_screen_active()==gps_screen;}
bool gps_screen_is_powered(){return gps_manager_powered();}
bool gps_screen_has_lock(){return gps_manager_internal_has_fix();}

void gps_tools_prepare(){from_tools=true;}
