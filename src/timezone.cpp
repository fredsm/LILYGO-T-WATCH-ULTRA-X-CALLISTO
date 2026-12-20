#include "timezone.h"
#include "gps_manager.h"
#include "tool_policy.h"
#include "status_cache.h"
#include "i2c_bus_manager.h"
#include "gps_aiding.h"
#include "event_manager.h"
#include "radio_manager.h"
#include "storage_manager.h"
#include <Arduino.h>
#include <LilyGoLib.h>
#include <Preferences.h>
#include <WiFi.h>
#include "network_access.h"
#include <SD.h>
#include <atomic>
#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#ifndef TWATCH_SIMULATOR
#include <WiFiUdp.h>
#include <esp_system.h>
#include <sys/time.h>
#include "task_policy.h"
#include "memory_manager.h"
#endif

void clock_screen_refresh();
namespace {
DateTimeConfig cfg;
bool legacy_manual=false, loaded=false, requested=false, gps_waiting=false, synced=false, attempted=false, attempt_ok=false;
uint32_t gps_started=0, last_attempt=0, last_sync_at=0;
std::atomic<uint32_t> generation{1};
// Logging and mesh workers can localize UTC without racing UI config edits.
std::atomic<uint32_t> display_zone{uint32_t(TimeZoneMode::GpsEstimate)|(1u<<8)|(720u<<16)};
void publish_zone(){
    display_zone.store(unsigned(cfg.zone)|(uint32_t(cfg.daylight)<<8)|(uint32_t(cfg.offset_minutes+720)<<16),std::memory_order_release);
}
std::atomic<bool> running{false}, wifi_event{false}, result_ready{false};
bool previous_wifi=false, previous_gps=false;
struct tm last_utc={};
TimeSource last_source=TimeSource::Rtc;
const char* status="Not synchronized";
char gps_progress[48];
constexpr uint32_t RETRY_MS=60000;
bool valid_date(const struct tm& t){
    if(t.tm_year<120||t.tm_year>160||t.tm_mon<0||t.tm_mon>11||t.tm_mday<1||t.tm_mday>31||t.tm_hour<0||t.tm_hour>23||t.tm_min<0||t.tm_min>59||t.tm_sec<0||t.tm_sec>59)return false;
    auto copy=t;auto seconds=mktime(&copy);
    return seconds!=-1&&copy.tm_year==t.tm_year&&copy.tm_mon==t.tm_mon&&copy.tm_mday==t.tm_mday;
}
time_t epoch(struct tm t){t.tm_isdst=0;return mktime(&t);}
// NVS has its own CRC. Version and source are encoded in the tag.
struct TrustAnchor { uint32_t tag=0, utc=0; };
static_assert(sizeof(TrustAnchor)==8,"Compact UTC trust record");
constexpr uint32_t trust_tag=0x54494d10;
TrustAnchor anchor;
bool anchor_restored=false, anchor_saved=false, rtc_sampled=false, rtc_attempted=false;
uint32_t rtc_at=0, rtc_epoch=0, rtc_attempt_at=0;
bool valid_anchor(const TrustAnchor& a){
    return (a.tag==trust_tag+unsigned(TimeSource::Gps)||a.tag==trust_tag+unsigned(TimeSource::Ntp))&&
        a.utc>=1577836800u&&a.utc<2871763200u;
}
bool clear_anchor(){
    anchor=TrustAnchor{};anchor_saved=false;rtc_sampled=false;rtc_attempted=false;
    Preferences p;if(!p.begin("date_time",false))return false;
    const bool ok=!p.isKey("aid-time")||p.remove("aid-time");p.end();return ok;
}
void load_anchor(){
    anchor=TrustAnchor{};rtc_sampled=false;rtc_attempted=false;anchor_restored=false;anchor_saved=false;
    Preferences p;if(!p.begin("date_time",true))return;
    TrustAnchor a;
    const bool ok=p.getBytesLength("aid-time")==sizeof(a)&&p.getBytes("aid-time",&a,sizeof(a))==sizeof(a);
    p.end();if(ok&&valid_anchor(a)){anchor=a;anchor_restored=true;anchor_saved=true;}
}
// Read actual hardware, not the extrapolated status cache. No I2C retry loop.
enum class RtcCheck { Ok, Unavailable, Invalid };
RtcCheck read_rtc(uint32_t& result){
    if(!ui_task_is_owner()||!i2c_bus_ready(0x51))return RtcCheck::Unavailable;
    const auto failures=i2c_bus_failures();
    const bool integrity=instance.rtc.isClockIntegrityGuaranteed(), running=instance.rtc.isRunning();
    struct tm t{};instance.rtc.getDateTime(&t);
    if(i2c_bus_failures()!=failures)return RtcCheck::Unavailable;
    if(!integrity||!running||!valid_date(t))return RtcCheck::Invalid;
    result=uint32_t(epoch(t));return RtcCheck::Ok;
}
void establish_anchor(const struct tm& t,TimeSource source){
    rtc_sampled=false;rtc_attempted=false;anchor_restored=false;anchor_saved=false;
    const uint32_t stamp=uint32_t(epoch(t));uint32_t read=0;
    if(read_rtc(read)!=RtcCheck::Ok||read<stamp||read-stamp>2){clear_anchor();return;}
    anchor.tag=trust_tag+unsigned(source);anchor.utc=stamp;
    rtc_epoch=read;rtc_at=millis();rtc_sampled=true;
    Preferences p;
    if(p.begin("date_time",false)){anchor_saved=p.putBytes("aid-time",&anchor,sizeof(anchor))==sizeof(anchor);p.end();}
}
void utc_breakdown(time_t stamp,struct tm& utc){
#ifdef _WIN32
    gmtime_s(&utc,&stamp);
#else
    gmtime_r(&stamp,&utc);
#endif
}
int sunday(int year,int month,int nth){
    struct tm t={};t.tm_year=year;t.tm_mon=month;t.tm_mday=1;
    mktime(&t);return 1+(7-t.tm_wday)%7+7*(nth-1);
}
time_t boundary(int year,int month,int day,int hour,int offset){
    struct tm t={};t.tm_year=year;t.tm_mon=month;t.tm_mday=day;t.tm_hour=hour;return epoch(t)-offset*60;
}
bool host_valid(const char* name,bool optional){
    size_t n=strnlen(name,96);if(!n)return optional;if(n>=96)return false;
    for(size_t i=0;i<n;++i){char c=name[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return false;}
    return true;
}
bool valid(const DateTimeConfig& c){
    return unsigned(c.source)<=unsigned(TimeSource::Ntp)&&unsigned(c.interval)<=unsigned(TimeInterval::Daily)&&
        unsigned(c.zone)<unsigned(TimeZoneMode::Count)&&c.offset_minutes>=-720&&c.offset_minutes<=840&&c.offset_minutes%15==0&&
        host_valid(c.primary,true)&&host_valid(c.secondary,true)&&(c.source!=TimeSource::Ntp||c.primary[0]);
}
bool persist(const DateTimeConfig& c){
    char buf[260];int n=snprintf(buf,sizeof(buf),"%u,%u,%u,%d,%u,%s,%s",unsigned(c.source),unsigned(c.interval),unsigned(c.zone),int(c.offset_minutes),unsigned(c.daylight),c.primary,c.secondary);
    if(n<=0||size_t(n)>=sizeof(buf))return false;
    Preferences p;if(!p.begin("date_time",false))return false;
    bool ok=p.putString("config",buf)==size_t(n);p.end();return ok;
}
bool decode(const char* data,DateTimeConfig& c){
    unsigned source,interval,zone,dst;int offset,used=0;
    if(sscanf(data,"%u,%u,%u,%d,%u,%n",&source,&interval,&zone,&offset,&dst,&used)!=5||!used||
        source>3||interval>3||zone>=unsigned(TimeZoneMode::Count)||offset< -720||offset>840||dst>1)return false;
    const char* start=data+used;const char* split=strchr(start,',');
    if(!split||size_t(split-start)>=sizeof(c.primary)||strlen(split+1)>=sizeof(c.secondary))return false;
    c.source=TimeSource(source);c.interval=TimeInterval(interval);c.zone=TimeZoneMode(zone);c.offset_minutes=offset;c.daylight=dst;
    memset(c.primary,0,sizeof(c.primary));memcpy(c.primary,start,split-start);strcpy(c.secondary,split+1);
    return valid(c);
}
void cancel(){
    generation.fetch_add(1);requested=false;gps_waiting=false;gps_manager_release(GpsClient::TimeSync);
}
void apply_utc(const struct tm& t,TimeSource source){
    instance.rtc.setDateTime(t.tm_year+1900,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec);
    instance.rtc.hwClockRead();status_cache_sample_clock();
    if(source==TimeSource::Gps||source==TimeSource::Ntp)establish_anchor(t,source);
#ifndef TWATCH_SIMULATOR
    struct timeval tv={epoch(t),0};settimeofday(&tv,nullptr); // TLS and other UTC consumers
#endif
    last_utc=t;last_source=source;last_sync_at=millis();synced=true;status="Synchronized";clock_screen_refresh();
}
uint32_t cadence(){return cfg.interval==TimeInterval::Hourly?3600000u:86400000u;}
bool periodic(){return cfg.interval==TimeInterval::Hourly||cfg.interval==TimeInterval::Daily;}
#ifndef TWATCH_SIMULATOR
struct Work {DateTimeConfig config;uint32_t generation;};
Work work;
bool query_ntp(const char* host,uint32_t gen,struct tm& utc,int& blocked){
    if(!*host||gen!=generation.load()||WiFi.status()!=WL_CONNECTED||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi)))return false;
    if(!network_access_host("Date & Time",host,"NTP")){blocked=1;return false;}
    IPAddress ip;if(!WiFi.hostByName(host,ip))return false;
    if(!network_access_host("Date & Time",ip.toString().c_str(),"NTP")){blocked=1;return false;}
    if(gen!=generation.load()||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi)))return false;
    WiFiUDP udp;if(!udp.begin(0))return false;
    uint8_t request[48]={};request[0]=0x23; // NTP v4 client
    esp_fill_random(request+40,8); // nonce echoed in originate field
    if(!udp.beginPacket(ip,123)||udp.write(request,sizeof(request))!=sizeof(request)||!udp.endPacket())return false;
    const uint32_t start=millis();
    while(uint32_t(millis()-start)<4000&&gen==generation.load()&&WiFi.status()==WL_CONNECTED&&!(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi))){
        int n=udp.parsePacket();
        if(n>=48){
            uint8_t reply[48];int count=udp.read(reply,sizeof(reply));
            if(count==48&&udp.remoteIP()==ip&&udp.remotePort()==123&&(reply[0]>>6)!=3&&(reply[0]&7)==4&&reply[1]>=1&&reply[1]<=15&&!memcmp(reply+24,request+40,8)){
                uint32_t sec=(uint32_t(reply[40])<<24)|(uint32_t(reply[41])<<16)|(uint32_t(reply[42])<<8)|reply[43];
                int64_t seconds=int64_t(sec)-2208988800LL;if(seconds<1577836800LL)seconds+=4294967296LL;
                time_t stamp=time_t(seconds);utc_breakdown(stamp,utc);
                if(valid_date(utc))return true;
            }
        }
        delay(25);
    }
    return false;
}
void worker(void*){
    tw_memory::stack_enter(MemoryOwner::TimeSync,8192);
    const Work w=work;UiEvent result;result.kind=UiEventKind::Timezone;result.generation=w.generation;
    if(radio_job_begin(RadioJob::TimeSync)){
        result.first=query_ntp(w.config.primary,w.generation,result.utc,result.value)||query_ntp(w.config.secondary,w.generation,result.utc,result.value);
        radio_job_end(RadioJob::TimeSync);
    }
    event_publish(result);result_ready.store(true);running.store(false,std::memory_order_release);
    tw_memory::stack_leave(MemoryOwner::TimeSync,8192);vTaskDelete(nullptr);
}
void got_ip(arduino_event_id_t,arduino_event_info_t){wifi_event.store(true);event_idle_notify();}
#endif
}
const DateTimeConfig& timezone_config(){return cfg;}
void timezone_legacy_manual(bool on){if(!loaded)legacy_manual=on;}
void timezone_load_on_boot(){
    cfg=DateTimeConfig{};Preferences p;bool restored=false;
    if(p.begin("date_time",true)){auto data=p.getString("config","");p.end();restored=decode(data.c_str(),cfg);}
    if(!restored){
        cfg=DateTimeConfig{};
        // Legacy manual RTC stored local wall time. Preserve it as UTC/fixed 0
        // until the user selects their correct zone and re-enters manual time.
        if(legacy_manual){cfg.source=TimeSource::Manual;cfg.zone=TimeZoneMode::Fixed;cfg.daylight=false;}
        else {
            StorageAccess access;if(access&&instance.isCardReady()){
                File f=SD.open("/Settings/timezone.txt",FILE_READ);
                if(f){char buf[32]={};f.readBytes(buf,sizeof(buf)-1);f.close();int off;
                    if(sscanf(buf,"offset=%d",&off)==1&&off>=-12&&off<=14){cfg.offset_minutes=off*60;cfg.zone=TimeZoneMode::Fixed;cfg.daylight=false;}
                }
            }
        }
        persist(cfg);
    }
    load_anchor();
    publish_zone();loaded=true;cancel();synced=false;attempted=false;attempt_ok=false;previous_wifi=false;previous_gps=false;status="Not synchronized";
#ifndef TWATCH_SIMULATOR
    // Seed the system UTC clock from the battery-backed RTC even offline.
    struct tm utc={};status_cache_clock(&utc);
    if(valid_date(utc)){struct timeval tv={epoch(utc),0};settimeofday(&tv,nullptr);}
#endif
    clock_screen_refresh();
}
void timezone_init(){
    // Keep libc and all epoch calculations in UTC, regardless of display zone.
#ifdef _WIN32
    _putenv_s("TZ","UTC0");_tzset();
#else
    setenv("TZ","UTC0",1);tzset();
#endif
#ifndef TWATCH_SIMULATOR
    WiFi.onEvent(got_ip,ARDUINO_EVENT_WIFI_STA_GOT_IP);
#endif
}
bool timezone_config_valid(const DateTimeConfig& c){return valid(c);}
bool timezone_save(const DateTimeConfig& c){
    if(!valid(c))return false;
    if(c.source==cfg.source&&c.interval==cfg.interval&&c.zone==cfg.zone&&
       c.offset_minutes==cfg.offset_minutes&&c.daylight==cfg.daylight&&
       !strcmp(c.primary,cfg.primary)&&!strcmp(c.secondary,cfg.secondary))return true;
    if(!persist(c))return false;
    bool changed=c.source!=cfg.source||c.interval!=cfg.interval||strcmp(c.primary,cfg.primary)||strcmp(c.secondary,cfg.secondary);
    cfg=c;publish_zone();if(changed){cancel();attempted=false;attempt_ok=false;previous_wifi=false;previous_gps=false;}
    if(!timezone_running())status="Settings saved";
    clock_screen_refresh();return true;
}
int timezone_offset_minutes(const DateTimeConfig& c,const struct tm& utc){
    int base=c.offset_minutes;bool us=false,eu=false;
    switch(c.zone){
        case TimeZoneMode::Eastern:base=-300;us=true;break;
        case TimeZoneMode::Central:base=-360;us=true;break;
        case TimeZoneMode::Mountain:base=-420;us=true;break;
        case TimeZoneMode::Pacific:base=-480;us=true;break;
        case TimeZoneMode::Alaska:base=-540;us=true;break;
        case TimeZoneMode::Hawaii:base=-600;break;
        case TimeZoneMode::London:base=0;eu=true;break;
        case TimeZoneMode::CentralEurope:base=60;eu=true;break;
        case TimeZoneMode::India:base=330;break;
        case TimeZoneMode::Japan:base=540;break;
        case TimeZoneMode::GpsEstimate:case TimeZoneMode::Fixed:break;
        default:break;
    }
    if(!c.daylight||(!us&&!eu))return base;
    int y=utc.tm_year;time_t now=epoch(utc),start,end;
    if(us){
        start=boundary(y,2,sunday(y,2,2),2,base);
        end=boundary(y,10,sunday(y,10,1),2,base+60);
    }else{
        // EU/UK: last Sunday of March/October, 01:00 UTC.
        struct tm march={};march.tm_year=y;march.tm_mon=2;march.tm_mday=31;mktime(&march);
        struct tm oct=march;oct.tm_mon=9;oct.tm_mday=31;mktime(&oct);
        start=boundary(y,2,31-march.tm_wday,1,0);end=boundary(y,9,31-oct.tm_wday,1,0);
    }
    return base+(now>=start&&now<end?60:0);
}
void timezone_localize(struct tm* utc){
    if(!utc)return;
    const uint32_t packed=display_zone.load(std::memory_order_acquire);
    DateTimeConfig local;local.zone=TimeZoneMode(packed&255);local.daylight=(packed&(1u<<8))!=0;
    local.offset_minutes=int(packed>>16)-720;
    int offset=timezone_offset_minutes(local,*utc);
    if(!offset)return;utc->tm_min+=offset;utc->tm_isdst=0;mktime(utc);
}
bool timezone_set_manual(const struct tm& local,const DateTimeConfig& settings){
    if(!valid_date(local))return false;
    DateTimeConfig c=settings;c.source=TimeSource::Manual;
    if(!valid(c))return false;
    // Try the standard and daylight offsets. Fall-back ambiguity selects
    // standard time; the nonexistent spring-forward hour is rejected.
    DateTimeConfig standard=c;standard.daylight=false;
    time_t t=epoch(local);int base=timezone_offset_minutes(standard,local);
    struct tm utc={};bool matched=false;
    for(int offset:{base,base+60}){
        time_t stamp=t-offset*60;utc_breakdown(stamp,utc);
        if(timezone_offset_minutes(c,utc)==offset){matched=true;break;}
    }
    if(!matched||!valid_date(utc))return false;
    // Do not alter hardware time while a stale trusted anchor could survive reboot.
    if(!clear_anchor()){status="Could not clear trusted UTC";return false;}
    if(!timezone_save(c))return false;
    apply_utc(utc,TimeSource::Manual);return true;
}
void timezone_gps_fix(const struct tm& utc,double lat,double lon){
    if(!valid_date(utc)||!gps_manager_internal_has_fix()||!std::isfinite(lat)||!std::isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return;
    if(cfg.zone==TimeZoneMode::GpsEstimate){
        int offset=int(std::floor((lon+7.5)/15.0))*60;
        if(offset!=cfg.offset_minutes){auto next=cfg;next.offset_minutes=offset;if(persist(next)){cfg=next;publish_zone();clock_screen_refresh();}}
    }
    if(cfg.source!=TimeSource::Gps)return;
    if(!previous_gps&&cfg.interval==TimeInterval::OnConnection)attempted=false;
    previous_gps=true;
    if(!requested&&!(cfg.interval==TimeInterval::OnConnection&&!attempted)&&!(periodic()&&(!attempted||uint32_t(millis()-last_attempt)>=cadence())))return;
    requested=false;attempted=true;last_attempt=millis();gps_waiting=false;gps_manager_release(GpsClient::TimeSync);
    apply_utc(utc,TimeSource::Gps);
}
bool timezone_sync_now(){
    if(cfg.source==TimeSource::Gps){
        // An existing lease already protects the fix in progress; do not extend the deadline.
        if(gps_waiting&&gps_manager_has_owner(GpsClient::TimeSync))return true;
        if(!gps_manager_acquire(GpsClient::TimeSync)){status="GPS unavailable or disabled";return false;}
        requested=true;gps_waiting=true;gps_started=millis();status="Waiting for GPS fix";return true;
    }
    if(cfg.source==TimeSource::Ntp){
        if(WiFi.status()!=WL_CONNECTED){status="Connect Wi-Fi first";return false;}
        if(requested||running.load())return true;
        requested=true;status="Waiting for network";return true;
    }
    status="Select GPS or NTP first";return false;
}
bool timezone_bg_urgent(){
    // Preserve GPS connection edges, cancellation and asynchronous completions.
    return requested || gps_waiting || wifi_event.load() || result_ready.load() ||
           previous_gps != gps_manager_powered();
}
void timezone_bg_tick(){
    if(!ui_task_is_owner())return;
    result_ready.store(false);
    bool gps=gps_manager_powered();if(gps&&!previous_gps&&cfg.interval==TimeInterval::OnConnection)attempted=false;previous_gps=gps;
    if(gps_waiting){
        const bool cancelled=!gps_manager_has_owner(GpsClient::TimeSync)||!radio_mode_allows(RadioKind::Gps);
        if(cancelled||uint32_t(millis()-gps_started)>=TIMEZONE_GPS_WAIT_MS){
            gps_manager_release(GpsClient::TimeSync);requested=false;gps_waiting=false;
            status=cancelled?"GPS sync cancelled":"GPS sync timed out";
        }
    }
    bool wifi=WiFi.status()==WL_CONNECTED;
    bool event=wifi_event.exchange(false);bool connected=wifi&&(!previous_wifi||event);previous_wifi=wifi;
    // A queued NTP request must not keep the status page polling after WiFi is lost.
    if(cfg.source==TimeSource::Ntp&&requested&&(!wifi||!radio_mode_allows(RadioKind::Wifi))){requested=false;status="NTP cancelled: WiFi unavailable";}
    if(cfg.source==TimeSource::Ntp&&cfg.interval==TimeInterval::OnConnection&&connected&&!running.load())requested=true;
    if(cfg.source==TimeSource::Ntp&&periodic()&&wifi&&(!attempted||uint32_t(millis()-last_attempt)>=(attempt_ok?cadence():RETRY_MS)))requested=true;
    UiEvent result;
    if(event_take(UiEventKind::Timezone,result)&&result.generation==generation.load()&&cfg.source==TimeSource::Ntp){
        attempt_ok=result.first&&valid_date(result.utc);
        if(attempt_ok)apply_utc(result.utc,TimeSource::Ntp);else status=result.value?"NTP blocked by Internet policy":"NTP sync failed";
    }
    if(cfg.source!=TimeSource::Ntp||!requested||!wifi||running.load()||radio_job_busy()||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi)))return;
    requested=false;attempted=true;attempt_ok=false;last_attempt=millis();status="Synchronizing NTP";
#ifdef TWATCH_SIMULATOR
    // Deterministic fixture; no network access in the simulator.
    if(network_access_host("Date & Time",cfg.primary,"NTP")||network_access_host("Date & Time",cfg.secondary,"NTP")){
        struct tm now={};status_cache_clock(&now);attempt_ok=true;apply_utc(now,TimeSource::Ntp);
    }else status="NTP blocked by Internet policy";
#else
    work={cfg,generation.load()};running.store(true);
    if(watch_tasks::start_background(worker,"tz_sync",8192,nullptr)!=pdPASS){running.store(false);status="NTP worker unavailable";}
#endif
}
int32_t timezone_gps_elapsed_seconds(){
    if(!gps_waiting)return -1;
    const uint32_t elapsed=uint32_t(millis()-gps_started)/1000u;
    return elapsed>TIMEZONE_GPS_WAIT_MS/1000u?TIMEZONE_GPS_WAIT_MS/1000u:elapsed;
}
const char* timezone_status(){
    int32_t elapsed=timezone_gps_elapsed_seconds();
    if(elapsed>=0){
        snprintf(gps_progress,sizeof(gps_progress),"GPS seeking %ld:%02ld / 5:00",(long)elapsed/60,(long)elapsed%60);
        return gps_progress;
    }
    return status;
}
bool timezone_last_sync(struct tm* utc,TimeSource* source){if(!synced)return false;if(utc)*utc=last_utc;if(source)*source=last_source;return true;}
bool timezone_gps_time(GpsAidTime& out){
    out=GpsAidTime{};
    if(!valid_anchor(anchor)||!ui_task_is_owner())return false;
    const uint32_t now=millis();
    if(!rtc_sampled||uint32_t(now-rtc_at)>=30000){
        if(rtc_attempted&&uint32_t(now-rtc_attempt_at)<1000)return false;
        rtc_attempted=true;rtc_attempt_at=now;
        uint32_t read=0;const auto check=read_rtc(read);
        if(check==RtcCheck::Unavailable)return false;
        const uint32_t elapsed=uint32_t(now-rtc_at)/1000;
        const int64_t delta=int64_t(read)-rtc_epoch-elapsed;
        // Allow rounding and conservative oscillator drift, reject clock jumps.
        if(check==RtcCheck::Invalid||read<anchor.utc||
           (rtc_sampled&&(delta>5+int64_t(elapsed)/10000||delta< -5-int64_t(elapsed)/10000))){
            clear_anchor();return false;
        }
        rtc_epoch=read;rtc_at=now;rtc_sampled=true;
    }
    out.epoch=int64_t(rtc_epoch)+uint32_t(now-rtc_at)/1000;
    const int64_t age=out.epoch-anchor.utc;
    if(age<0||age>gps_aiding::max_time_age){clear_anchor();return false;}
    out.age=uint32_t(age);out.uncertainty=gps_aiding::time_uncertainty(int32_t(age));
    out.source=TimeSource(anchor.tag-trust_tag);out.restored=anchor_restored;out.persisted=anchor_saved;
    utc_breakdown(time_t(out.epoch),out.utc);return true;
}
bool timezone_running(){return running.load()||gps_waiting||requested;}

int32_t timezone_last_sync_age_seconds(){
    if(!synced)return -1;
    // Use UTC to handle even very long uptimes without millis wrap. If the
    // cache is unavailable or inconsistent, keep the in-boot monotonic age.
    struct tm now={};status_cache_clock(&now);
    if(valid_date(now)){
        const int64_t age=int64_t(epoch(now))-int64_t(epoch(last_utc));
        if(age>=0&&age<=INT32_MAX)return int32_t(age);
    }
    return int32_t(uint32_t(millis()-last_sync_at)/1000u);
}
void timezone_format_sync_age(char* out,size_t size){
    const int32_t age=timezone_last_sync_age_seconds();
    if(age<0)snprintf(out,size,"--");
    else if(age<60)snprintf(out,size,"%ld sec ago",(long)age);
    else if(age<3600)snprintf(out,size,"%ld min ago",(long)age/60);
    else if(age<86400)snprintf(out,size,"%ld hr ago",(long)age/3600);
    else snprintf(out,size,"%ld d ago",(long)age/86400);
}
