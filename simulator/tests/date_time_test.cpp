#include "../../src/timezone.h"
#include "../../src/date_time_screen.h"
#include "../../src/settings_screen.h"
#include "../../src/shortcut_registry.h"
#include "../../src/tool_policy.h"
#include "../../src/gps_manager.h"
#include "../../src/status_cache.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include <lvgl.h>
#include <WiFi.h>
#include <LilyGoLib.h>
#include <array>
#include <cstring>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);return 1;}}while(0)
static struct tm date(int year,int month,int day,int hour,int minute=0){
    struct tm t={};t.tm_year=year-1900;t.tm_mon=month-1;t.tm_mday=day;t.tm_hour=hour;t.tm_min=minute;return t;
}
static lv_obj_t* find(lv_obj_t* root,const char* name){
    if(lv_obj_check_type(root,&lv_label_class)&&!strcmp(lv_label_get_text(root),name))return root;
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* v=find(lv_obj_get_child(root,i),name))return v;
    return nullptr;
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> b{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,b.data(),nullptr,sizeof(b),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* home=sim::create_clock();sim::initialize_screens(home);
    CHECK(timezone_config().source==TimeSource::Gps);
    GpsAidTime trusted;CHECK(!timezone_gps_time(trusted));
    WiFi.begin("SIM");timezone_bg_tick();CHECK(!timezone_last_sync(nullptr,nullptr)); // no default internet time request
    WiFi.disconnect();timezone_bg_tick();
    DateTimeConfig c=timezone_config();c.zone=TimeZoneMode::Eastern;c.daylight=true;
    CHECK(timezone_offset_minutes(c,date(2026,3,8,6,59))==-300);
    CHECK(timezone_offset_minutes(c,date(2026,3,8,7))==-240);
    CHECK(timezone_offset_minutes(c,date(2026,11,1,5,59))==-240);
    CHECK(timezone_offset_minutes(c,date(2026,11,1,6))==-300);
    c.zone=TimeZoneMode::London;
    CHECK(timezone_offset_minutes(c,date(2026,3,29,0,59))==0);
    CHECK(timezone_offset_minutes(c,date(2026,3,29,1))==60);
    CHECK(timezone_offset_minutes(c,date(2026,10,25,1))==0);
    c.zone=TimeZoneMode::India;CHECK(timezone_offset_minutes(c,date(2026,1,1,0))==330);
    c.zone=TimeZoneMode::Fixed;c.offset_minutes=345;c.source=TimeSource::Manual;
    CHECK(timezone_set_manual(date(2026,12,5,9,15),c));
    struct tm utc={};status_cache_clock(&utc);CHECK(utc.tm_hour==3&&utc.tm_min==30);
    timezone_localize(&utc);CHECK(utc.tm_hour==9&&utc.tm_min==15);
    c.zone=TimeZoneMode::Eastern;
    CHECK(!timezone_set_manual(date(2026,2,30,10),c)); // invalid calendar date
    CHECK(!timezone_set_manual(date(2026,3,8,2,30),c)); // spring DST gap
    CHECK(timezone_config().zone==TimeZoneMode::Fixed);
    CHECK(timezone_set_manual(date(2026,11,1,1,30),c)); // ambiguous, standard wins
    status_cache_clock(&utc);CHECK(utc.tm_hour==6&&utc.tm_min==30);
    c=timezone_config();c.source=TimeSource::Ntp;c.interval=TimeInterval::Manual;
    strcpy(c.primary,"192.168.4.1");c.secondary[0]=0;CHECK(timezone_save(c));
    timezone_load_on_boot();CHECK(timezone_config().source==TimeSource::Ntp&&!strcmp(timezone_config().primary,"192.168.4.1"));
    WiFi.disconnect();CHECK(!timezone_sync_now());
    WiFi.begin("SIM");timezone_bg_tick();CHECK(!timezone_last_sync(nullptr,nullptr)); // manual interval
    CHECK(timezone_sync_now());timezone_bg_tick();TimeSource s;CHECK(timezone_last_sync(&utc,&s)&&s==TimeSource::Ntp);
    CHECK(timezone_gps_time(trusted)&&trusted.source==TimeSource::Ntp&&!trusted.restored&&trusted.persisted);
    timezone_load_on_boot();CHECK(!timezone_last_sync(nullptr,nullptr));
    CHECK(timezone_gps_time(trusted)&&trusted.source==TimeSource::Ntp&&trusted.restored);
    c=timezone_config();c.interval=TimeInterval::OnConnection;CHECK(timezone_save(c));timezone_load_on_boot();
    timezone_bg_tick();CHECK(timezone_last_sync(nullptr,&s)&&s==TimeSource::Ntp);
    c.interval=TimeInterval::Hourly;CHECK(timezone_save(c));timezone_load_on_boot();timezone_bg_tick();
    CHECK(timezone_last_sync(nullptr,&s)&&s==TimeSource::Ntp);
    // A public NTP target is denied while LAN NTP and WiFi remain usable.
    strcpy(c.primary,"8.8.8.8");c.secondary[0]=0;c.interval=TimeInterval::Manual;CHECK(timezone_save(c));
    CHECK(timezone_sync_now());timezone_bg_tick();CHECK(!strcmp(timezone_status(),"NTP blocked by Internet policy")&&WiFi.status()==WL_CONNECTED);
    strcpy(c.primary,"192.168.4.1");CHECK(timezone_save(c));
    // Invalid host and empty primary cannot enable NTP.
    auto bad=c;bad.primary[0]=0;CHECK(!timezone_save(bad));
    strcpy(bad.primary,"http://invalid");CHECK(!timezone_save(bad));
    c=timezone_config();c.source=TimeSource::Rtc;CHECK(timezone_save(c));
    CHECK(!timezone_sync_now());c.source=TimeSource::Gps;c.zone=TimeZoneMode::GpsEstimate;CHECK(timezone_save(c));
    CHECK(gps_manager_acquire(GpsClient::Manual));
    CHECK(timezone_sync_now()&&gps_manager_has_owner(GpsClient::TimeSync));
    timezone_gps_fix(date(2026,12,5,14),35,-80);
    CHECK(timezone_last_sync(&utc,&s)&&s==TimeSource::Gps);
    CHECK(gps_manager_has_owner(GpsClient::Manual)&&!gps_manager_has_owner(GpsClient::TimeSync));
    CHECK(timezone_config().offset_minutes==-300);
    CHECK(timezone_last_sync_age_seconds()>=0);
    lv_tick_inc(60000);CHECK(timezone_last_sync_age_seconds()>=60);
    char age[32];timezone_format_sync_age(age,sizeof(age));CHECK(strstr(age,"min ago"));
    // Automatic sync never powers the receiver, and a manual request reuses
    // the existing lease without resetting its five-minute acquisition window.
    CHECK(timezone_sync_now());lv_tick_inc(120000);timezone_bg_tick();
    CHECK(timezone_running()&&timezone_gps_elapsed_seconds()==120);
    CHECK(strstr(timezone_status(),"2:00 / 5:00"));
    CHECK(timezone_sync_now());lv_tick_inc(179000);timezone_bg_tick();
    CHECK(timezone_running()&&timezone_gps_elapsed_seconds()==299);
    lv_tick_inc(1000);timezone_bg_tick();
    CHECK(!timezone_running()&&timezone_gps_elapsed_seconds()==-1);
    CHECK(!strcmp(timezone_status(),"GPS sync timed out"));
    CHECK(gps_manager_has_owner(GpsClient::Manual)&&!gps_manager_has_owner(GpsClient::TimeSync));
    struct tm last{};CHECK(timezone_last_sync(&last,&s)&&s==TimeSource::Gps&&last.tm_hour==14);
    gps_manager_release(GpsClient::Manual);
    timezone_bg_tick();CHECK(gps_manager_powered()&&!gps_manager_owners()&&gps_manager_cooldown_remaining()>0);
    lv_tick_inc(gps_manager_cooldown_setting());gps_manager_tick();CHECK(!gps_manager_powered());
    CHECK(timezone_sync_now()&&gps_manager_has_owner(GpsClient::TimeSync));
    gps_manager_force_off();timezone_bg_tick();CHECK(!timezone_running()&&!gps_manager_has_owner(GpsClient::TimeSync));
    // Dedicated settings entry plus shared registry, preserving settings origin.
    CHECK(tool_policy_protected("Date & Time"));
    settings_screen_show();CHECK(!find(lv_screen_active(),"Manual Time"));
    auto* title=find(lv_screen_active(),"Date & Time");CHECK(title);
    auto* row=lv_obj_get_parent(title);auto* open=find(row,"Open");CHECK(open);
    lv_obj_send_event(lv_obj_get_parent(open),LV_EVENT_CLICKED,nullptr);
    CHECK(date_time_screen_is_active()&&find(lv_screen_active(),"Save settings"));
    auto* primary=find(lv_screen_active(),"Primary NTP server");CHECK(primary);
    CHECK(lv_obj_has_flag(lv_obj_get_parent(primary),LV_OBJ_FLAG_HIDDEN));
    auto* source_label=find(lv_screen_active(),"Time source");CHECK(source_label);
    auto* source_dd=lv_obj_get_child(lv_obj_get_parent(source_label),lv_obj_get_index(source_label)+1);
    lv_dropdown_set_selected(source_dd,unsigned(TimeSource::Ntp));lv_obj_send_event(source_dd,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(!lv_obj_has_flag(lv_obj_get_parent(primary),LV_OBJ_FLAG_HIDDEN));
    lv_dropdown_set_selected(source_dd,unsigned(TimeSource::Rtc));lv_obj_send_event(source_dd,LV_EVENT_VALUE_CHANGED,nullptr);
    auto* sync=find(lv_screen_active(),"Sync now");CHECK(sync&&lv_obj_has_flag(lv_obj_get_parent(sync),LV_OBJ_FLAG_HIDDEN));
    CHECK(date_time_screen_back()&&settings_screen_is_active());
    CHECK(tool_catalog_open(ToolId::DateTime)&&date_time_screen_is_active());
    CHECK(date_time_screen_back());
    // GPS-derived UTC survives reboot, but an oscillator-stop flag or a
    // manual time edit cannot be used for MGA assistance.
    timezone_load_on_boot();CHECK(timezone_gps_time(trusted)&&trusted.source==TimeSource::Gps&&trusted.restored);
    instance.rtc.integrity=false;timezone_load_on_boot();CHECK(!timezone_gps_time(trusted));
    instance.rtc.integrity=true;timezone_load_on_boot();CHECK(!timezone_gps_time(trusted));
    c=timezone_config();c.source=TimeSource::Ntp;c.interval=TimeInterval::Manual;CHECK(timezone_save(c));
    CHECK(timezone_sync_now());timezone_bg_tick();CHECK(timezone_gps_time(trusted));
    const auto saved_base=instance.rtc.base;
    instance.rtc.base+=31*86400;timezone_load_on_boot();CHECK(!timezone_gps_time(trusted));
    instance.rtc.base=saved_base;timezone_load_on_boot();CHECK(!timezone_gps_time(trusted));
    CHECK(timezone_sync_now());timezone_bg_tick();CHECK(timezone_gps_time(trusted));
    CHECK(timezone_set_manual(date(2026,12,5,14),c));
    timezone_load_on_boot();CHECK(!timezone_gps_time(trusted));
    std::puts("Date & Time settings, DST, manual UTC, NTP fixture and GPS ownership passed");
    return 0;
}
