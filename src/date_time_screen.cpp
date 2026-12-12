#include "screen_owner.h"
#include "date_time_screen.h"
#include "timezone.h"
#include "settings_screen.h"
#include "tools_screen.h"
#include "keyboard_manager.h"
#include "status_cache.h"
#include <lvgl.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <initializer_list>

namespace {
lv_obj_t *screen=nullptr,*form=nullptr,*source,*interval,*zone,*offset,*dst,*primary,*secondary,*manual_panel,*ntp_panel,*keyboard,*status,*last,*now_label,*interval_panel,*offset_panel,*zone_hint,*sync_button,*interval_hint;
lv_obj_t* rollers[5];
bool settings_origin=false;
bool dirty=false;
lv_obj_t* label(lv_obj_t* parent,const char* text){
    auto* l=lv_label_create(parent);lv_obj_set_width(l,lv_pct(100));lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,text);return l;
}
lv_obj_t* panel(lv_obj_t* parent){
    auto* p=lv_obj_create(parent);lv_obj_set_width(p,lv_pct(100));lv_obj_set_height(p,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(p,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_bg_opa(p,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(p,0,0);lv_obj_set_style_pad_all(p,0,0);lv_obj_set_style_pad_row(p,8,0);
    lv_obj_clear_flag(p,LV_OBJ_FLAG_SCROLLABLE);return p;
}
lv_obj_t* dropdown(lv_obj_t* p,const char* title,const char* options){
    label(p,title);auto* d=lv_dropdown_create(p);lv_obj_set_width(d,lv_pct(100));lv_dropdown_set_options(d,options);return d;
}
void show(lv_obj_t* p,bool on){if(on)lv_obj_clear_flag(p,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(p,LV_OBJ_FLAG_HIDDEN);}
void update_visibility(){
    auto selected=TimeSource(lv_dropdown_get_selected(source));auto z=TimeZoneMode(lv_dropdown_get_selected(zone));
    show(manual_panel,selected==TimeSource::Manual);
    show(ntp_panel,selected==TimeSource::Ntp);
    show(interval_panel,selected==TimeSource::Ntp||selected==TimeSource::Gps);
    show(offset_panel,z==TimeZoneMode::Fixed);
    show(dst,(z>=TimeZoneMode::Eastern&&z<=TimeZoneMode::Alaska)||z==TimeZoneMode::London||z==TimeZoneMode::CentralEurope);
    show(sync_button,selected==TimeSource::Gps||selected==TimeSource::Ntp);
    if(dirty||!timezone_running())lv_obj_clear_state(sync_button,LV_STATE_DISABLED);else lv_obj_add_state(sync_button,LV_STATE_DISABLED);
    lv_label_set_text(interval_hint,selected==TimeSource::Gps?"Automatic sync reuses GPS fixes. Sync now waits up to 5 min.":"Requires connected WiFi. Sync now uses the configured NTP servers.");
    if(selected!=TimeSource::Ntp)watch_keyboard_hide(keyboard);
    lv_label_set_text(zone_hint,z==TimeZoneMode::GpsEstimate?"GPS estimates longitude only; select a region for exact DST.": "Regional DST rules apply only to supported regions.");
}
void change(lv_event_t*){dirty=true;lv_label_set_text(status,"Unsaved changes");update_visibility();}
lv_obj_t* button(lv_obj_t* p,const char* name,lv_event_cb_t cb){
    auto* b=lv_button_create(p);lv_obj_set_size(b,lv_pct(100),52);auto* l=lv_label_create(b);lv_label_set_text(l,name);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
lv_obj_t* field(lv_obj_t* p,const char* title){
    label(p,title);auto* t=lv_textarea_create(p);lv_textarea_set_one_line(t,true);lv_textarea_set_max_length(t,95);lv_obj_set_width(t,lv_pct(100));
    lv_textarea_set_accepted_chars(t,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
    lv_obj_add_event_cb(t,[](lv_event_t* e){auto* t=static_cast<lv_obj_t*>(lv_event_get_target(e));lv_obj_update_layout(form);lv_area_t a;lv_obj_get_coords(t,&a);lv_obj_scroll_to_y(form,lv_obj_get_scroll_y(form)+a.y1-90,LV_ANIM_OFF);watch_keyboard_show(keyboard,t);},LV_EVENT_FOCUSED,nullptr);
    lv_obj_add_event_cb(t,[](lv_event_t*){dirty=true;lv_label_set_text(status,"Unsaved changes");},LV_EVENT_VALUE_CHANGED,nullptr);return t;
}
const char* source_name(TimeSource s){switch(s){case TimeSource::Manual:return "Manual";case TimeSource::Gps:return "GPS";case TimeSource::Ntp:return "NTP";default:return "RTC";}}
void refresh(){
    if(!date_time_screen_is_active())return;
    struct tm t={};status_cache_clock(&t);int off=timezone_offset_minutes(timezone_config(),t);timezone_localize(&t);char b[112];
    char local[32];strftime(local,sizeof(local),"%Y-%m-%d %H:%M:%S",&t);
    int magnitude=off<0?-off:off;
    snprintf(b,sizeof(b),"%s\nUTC%c%02d:%02d",local,off<0?'-':'+',magnitude/60,magnitude%60);lv_label_set_text(now_label,status_cache_snapshot().clock_valid?b:"Clock unavailable");
    struct tm previous={};TimeSource s;
    if(timezone_last_sync(&previous,&s)){
        char stamp[40];strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S UTC",&previous);
        char age[28];timezone_format_sync_age(age,sizeof(age));
        snprintf(b,sizeof(b),"Last sync: %s · %s\n%s",source_name(s),age,stamp);lv_label_set_text(last,b);
    }else lv_label_set_text(last,"Last sync: none this boot");
    if(!dirty)lv_label_set_text(status,timezone_status());
    if(dirty||!timezone_running())lv_obj_clear_state(sync_button,LV_STATE_DISABLED);else lv_obj_add_state(sync_button,LV_STATE_DISABLED);
}
DateTimeConfig read_config(){
    DateTimeConfig c=timezone_config();c.source=TimeSource(lv_dropdown_get_selected(source));
    if(c.source==TimeSource::Gps||c.source==TimeSource::Ntp)c.interval=TimeInterval(lv_dropdown_get_selected(interval));c.zone=TimeZoneMode(lv_dropdown_get_selected(zone));
    if(c.zone==TimeZoneMode::Fixed)c.offset_minutes=int(lv_dropdown_get_selected(offset))*15-720;
    if((c.zone>=TimeZoneMode::Eastern&&c.zone<=TimeZoneMode::Alaska)||c.zone==TimeZoneMode::London||c.zone==TimeZoneMode::CentralEurope)c.daylight=lv_obj_has_state(dst,LV_STATE_CHECKED);
    if(c.source==TimeSource::Ntp){
        snprintf(c.primary,sizeof(c.primary),"%s",lv_textarea_get_text(primary));snprintf(c.secondary,sizeof(c.secondary),"%s",lv_textarea_get_text(secondary));
    }return c;
}
bool save(){
    if(!timezone_save(read_config())){dirty=true;lv_label_set_text(status,"Invalid settings or flash write failed");return false;}
    watch_keyboard_hide(keyboard);dirty=false;lv_label_set_text(status,"Settings saved");return true;
}
void load_manual(){
    struct tm t={};status_cache_clock(&t);timezone_localize(&t);
    int values[]={std::max(0,std::min(40,t.tm_year-120)),std::max(0,t.tm_mon),std::max(0,t.tm_mday-1),t.tm_hour,t.tm_min};
    for(unsigned i=0;i<5;++i)lv_roller_set_selected(rollers[i],values[i],LV_ANIM_OFF);
}
void create(){
    screen=owned_screen_create("Date & Time","date time");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_all(screen,0,0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    form=lv_obj_create(screen);lv_obj_set_size(form,lv_pct(100),lv_pct(100));lv_obj_center(form);
    lv_obj_set_style_bg_color(form,lv_color_black(),0);lv_obj_set_style_border_width(form,0,0);
    lv_obj_set_style_pad_hor(form,30,0);lv_obj_set_style_pad_top(form,36,0);lv_obj_set_style_pad_bottom(form,54,0);
    lv_obj_set_style_pad_row(form,10,0);lv_obj_set_flex_flow(form,LV_FLEX_FLOW_COLUMN);lv_obj_set_scroll_dir(form,LV_DIR_VER);
    auto* title=label(form,"DATE & TIME");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    now_label=label(form,"");last=label(form,"");status=label(form,"");
    source=dropdown(form,"Time source","RTC only\nManual\nGPS (offline)\nNTP (Wi-Fi)");
    interval_panel=panel(form);interval=dropdown(interval_panel,"Sync interval","Manual only\nOn connection / GPS fix\nHourly\nDaily");
    interval_hint=label(interval_panel,"");
    ntp_panel=panel(form);primary=field(ntp_panel,"Primary NTP server");secondary=field(ntp_panel,"Secondary NTP server (optional)");
    label(ntp_panel,"Use a LAN hostname or IP for local-only sync. No IP geolocation.");
    zone=dropdown(form,"Timezone","Fixed UTC offset\nAmerica/New_York\nAmerica/Chicago\nAmerica/Denver\nAmerica/Los_Angeles\nAmerica/Anchorage\nPacific/Honolulu\nEurope/London\nCentral Europe\nAsia/Kolkata\nAsia/Tokyo\nGPS estimate");
    offset_panel=panel(form);char offsets[1200]={};size_t n=0;
    for(int m=-720;m<=840;m+=15){int a=m<0?-m:m;n+=snprintf(offsets+n,sizeof(offsets)-n,"%sUTC%c%02d:%02d",n?"\n":"",m<0?'-':'+',a/60,a%60);}
    offset=dropdown(offset_panel,"UTC offset",offsets);
    dst=lv_checkbox_create(form);lv_checkbox_set_text(dst,"Regional daylight saving");lv_obj_set_style_text_color(dst,lv_color_white(),0);
    zone_hint=label(form,"");
    manual_panel=panel(form);label(manual_panel,"Local date and time");
    auto* row=lv_obj_create(manual_panel);lv_obj_set_size(row,lv_pct(100),116);lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(row,0,0);lv_obj_set_style_pad_all(row,0,0);lv_obj_set_style_pad_column(row,3,0);lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
    const int lows[]={2020,1,1,0,0},highs[]={2060,12,31,23,59},widths[]={78,60,60,60,60};
    const char* headers[]={"Year","Month","Day","Hour","Min"};
    for(int i=0;i<5;++i){
        auto* column=panel(row);lv_obj_set_width(column,widths[i]);label(column,headers[i]);
        char opts[256]={};size_t n=0;for(int v=lows[i];v<=highs[i];++v)n+=snprintf(opts+n,sizeof(opts)-n,"%s%0*d",n?"\n":"",i?2:4,v);
        rollers[i]=lv_roller_create(column);lv_roller_set_options(rollers[i],opts,LV_ROLLER_MODE_NORMAL);lv_roller_set_visible_row_count(rollers[i],3);lv_obj_set_width(rollers[i],widths[i]);
    }
    button(manual_panel,"Set local time",[](lv_event_t*){
        auto c=read_config();struct tm t={};t.tm_year=120+lv_roller_get_selected(rollers[0]);t.tm_mon=lv_roller_get_selected(rollers[1]);t.tm_mday=1+lv_roller_get_selected(rollers[2]);t.tm_hour=lv_roller_get_selected(rollers[3]);t.tm_min=lv_roller_get_selected(rollers[4]);
        if(!timezone_set_manual(t,c)){dirty=true;lv_label_set_text(status,"Invalid date/time, DST gap or save failed");return;}
        dirty=false;refresh();
    });
    button(form,"Save settings",[](lv_event_t*){if(save())refresh();});
    sync_button=button(form,"Sync now",[](lv_event_t*){if(save()){timezone_sync_now();refresh();}});
    for(auto* p:{source,interval,zone,offset,dst})lv_obj_add_event_cb(p,change,LV_EVENT_VALUE_CHANGED,nullptr);
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Compact);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_timer_create([](lv_timer_t*){refresh();},1000,nullptr);
}
void open(bool from_settings){
    if(!screen)create();settings_origin=from_settings;
    auto c=timezone_config();lv_dropdown_set_selected(source,unsigned(c.source));lv_dropdown_set_selected(interval,unsigned(c.interval));lv_dropdown_set_selected(zone,unsigned(c.zone));lv_dropdown_set_selected(offset,(c.offset_minutes+720)/15);
    if(c.daylight)lv_obj_add_state(dst,LV_STATE_CHECKED);else lv_obj_clear_state(dst,LV_STATE_CHECKED);
    lv_textarea_set_text(primary,c.primary);lv_textarea_set_text(secondary,c.secondary);load_manual();dirty=false;update_visibility();lv_obj_scroll_to_y(form,0,LV_ANIM_OFF);lv_scr_load(screen);refresh();
}
}
bool date_time_screen_is_active(){return screen&&lv_screen_active()==screen;}
void date_time_screen_show(){open(false);}
void date_time_screen_show_from_settings(){open(true);}
bool date_time_screen_back(){if(!date_time_screen_is_active())return false;watch_keyboard_hide(keyboard);if(settings_origin)settings_screen_show();else tools_screen_show();return true;}
