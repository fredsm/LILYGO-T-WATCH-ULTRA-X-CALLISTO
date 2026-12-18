#include "startup_trace.h"
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cstddef>
#include <type_traits>
#ifndef TWATCH_SIMULATOR
#include <esp_attr.h>
#endif

namespace {
constexpr uint32_t current_magic=0x53544301,history_magic=0x53544801;
struct Current {
    uint32_t magic;
    StartupTraceEntry entry;
    uint8_t active, reserved[3];
    uint32_t checksum;
};
struct History {
    uint32_t magic,count;
    StartupTraceEntry entries[startup_trace_limit];
    uint32_t checksum;
};
static_assert(sizeof(Current)<=128&&sizeof(History)<=512,"Bound startup diagnostics");
static_assert(std::is_trivial<Current>::value,"RTC breadcrumb must not have a startup constructor");
#ifdef TWATCH_SIMULATOR
Current rtc{};
#else
RTC_NOINIT_ATTR Current rtc;
#endif
Current current{};
History history{};
StartupTraceEntry previous_interrupted{};
bool saved=true,first_pass=false,current_write_failed=false;
uint32_t settling_since=0;
uint32_t hash(const void* data,size_t n){
    auto* p=static_cast<const uint8_t*>(data);uint32_t h=2166136261u;
    while(n--)h=(h^*p++)*16777619u;
    return h;
}
bool valid_entry(const StartupTraceEntry& e){
    return e.attempt&&unsigned(e.stage)<unsigned(StartupStage::Count)&&
        unsigned(e.mode)<=unsigned(StartupMode::Recovery)&&e.retained<=1&&
        std::memchr(e.build,0,sizeof(e.build));
}
bool valid(const Current& r){
    return r.magic==current_magic&&r.active<=1&&valid_entry(r.entry)&&
        r.checksum==hash(&r,offsetof(Current,checksum));
}
bool valid(const History& h){
    if(h.magic!=history_magic||h.count>startup_trace_limit||
       h.checksum!=hash(&h,offsetof(History,checksum)))return false;
    for(unsigned i=0;i<h.count;++i)if(!valid_entry(h.entries[i]))return false;
    return true;
}
void update_rtc(){
    current.checksum=hash(&current,offsetof(Current,checksum));
    std::memcpy(&rtc,&current,sizeof(current));
}
template<class T> bool put(const char* key,const T& value){
    Preferences p;if(!p.begin("startup-trace",false))return false;
    bool ok=p.putBytes(key,&value,sizeof(value))==sizeof(value);p.end();return ok;
}
void checkpoint(bool final=false){
    update_rtc();
    // If flash refuses a checkpoint, keep recording RTC evidence but
    // don't repeatedly enter the NVS write path on the same boot.
    if(current_write_failed&&!final)return;
    if(!put("current",current)){saved=false;current_write_failed=true;}
}
bool durable_stage(StartupStage stage){
    switch(stage){
        case StartupStage::Board:case StartupStage::Sd:case StartupStage::PowerInput:
        case StartupStage::RadioStartup:case StartupStage::FirstFrame:case StartupStage::Rescue:
            return true;
        default:return false;
    }
}
void append(const StartupTraceEntry& e){
    // If a reset interrupted begin() after the history commit, don't duplicate it.
    if(history.count&&history.entries[0].attempt==e.attempt)return;
    if(history.count<startup_trace_limit)++history.count;
    for(unsigned i=history.count-1;i>0;--i)history.entries[i]=history.entries[i-1];
    history.entries[0]=e;
    history.checksum=hash(&history,offsetof(History,checksum));
    if(!put("history",history))saved=false;
}
}
void startup_trace_begin(uint32_t reason,uint32_t now,const char* build){
    saved=true;first_pass=false;current_write_failed=false;settling_since=0;previous_interrupted={};
    Current previous{};history={};history.magic=history_magic;
    Preferences p;
    if(p.begin("startup-trace",false)){
        if(p.isKey("current")&&(p.getBytesLength("current")!=sizeof(previous)||
           p.getBytes("current",&previous,sizeof(previous))!=sizeof(previous)||!valid(previous))){
            previous={};saved=false;
        }
        if(p.isKey("history")&&(p.getBytesLength("history")!=sizeof(history)||
           p.getBytes("history",&history,sizeof(history))!=sizeof(history)||!valid(history))){
            history={};history.magic=history_magic;saved=false;
        }
        p.end();
    }else saved=false;
    // RTC adds detail within the bounded settling period. It must match
    // the durable attempt, or be newer if a checkpoint write failed.
    bool retained=valid(rtc)&&(!valid(previous)||rtc.entry.attempt>previous.entry.attempt||
        (rtc.entry.attempt==previous.entry.attempt&&!std::strcmp(rtc.entry.build,previous.entry.build)));
    if(retained)std::memcpy(&previous,&rtc,sizeof(previous));
    uint32_t attempt=valid(previous)?previous.entry.attempt:0;
    if(history.count&&history.entries[0].attempt>attempt)attempt=history.entries[0].attempt;
    if(valid(previous)&&previous.active){
        auto e=previous.entry;e.reset_reason=reason;e.retained=retained?1:0;
        previous_interrupted=e;append(e);
    }
    current={};current.magic=current_magic;current.active=1;
    current.entry.attempt=attempt==UINT32_MAX?1:attempt+1;
    current.entry.at_ms=now;
    std::snprintf(current.entry.build,sizeof(current.entry.build),"%s",build?build:"Unknown");
    checkpoint();
}
void startup_trace_mode(StartupMode mode){
    if(!current.active||current.entry.mode==mode)return;
    current.entry.mode=mode;checkpoint();
}
void startup_trace_mark(StartupStage stage,uint32_t now){
    if(!current.active||current.entry.stage==stage)return;
    current.entry.stage=stage;current.entry.at_ms=now;
    // Keep the detailed stage in RTC. Only a small number of major setup
    // boundaries are flash-backed. No per-job writes in the first loop.
    if(!first_pass&&durable_stage(stage))checkpoint();else update_rtc();
}
void startup_trace_detail(StartupStage stage,uint32_t now){
    if(!current.active||current.entry.stage==stage)return;
    current.entry.stage=stage;current.entry.at_ms=now;update_rtc();
}
bool startup_stage_before_first_frame(StartupStage stage){
    return unsigned(stage)<=unsigned(StartupStage::FirstFrame)||
        (unsigned(stage)>=unsigned(StartupStage::PowerUsbPolicy)&&unsigned(stage)<=unsigned(StartupStage::PowerBackIrq));
}
void startup_trace_complete(uint32_t now){
    if(!current.active)return;
    current.entry.stage=StartupStage::Complete;current.entry.at_ms=now;current.active=0;
    checkpoint(true);
}
void startup_trace_loop_completed(uint32_t now){
    if(!current.active)return;
    if(!first_pass){
        first_pass=true;settling_since=now;
        current.entry.stage=StartupStage::Settling;current.entry.at_ms=now;checkpoint();
    }else if(uint32_t(now-settling_since)>=startup_trace_stable_ms)startup_trace_complete(now);
    else startup_trace_mark(StartupStage::Settling,now);
}
bool startup_trace_active(){return current.active!=0;}
bool startup_trace_saved(){return saved;}
unsigned startup_trace_count(){return history.count;}
bool startup_trace_read(unsigned i,StartupTraceEntry& out){
    if(i>=history.count)return false;out=history.entries[i];return true;
}
bool startup_trace_previous_interrupted(StartupTraceEntry& out){
    if(!previous_interrupted.attempt)return false;out=previous_interrupted;return true;
}
const char* startup_stage_name(StartupStage s){
    static const char* const names[]={
        "Core initialization","Board initialization","Display initialization","Boot splash",
        "SD admission","Vault / ID storage","Tool policy / layout","USB SD initialization",
        "Alarm / weather settings","Watch face construction","Radio / navigation screens",
        "Settings / tool launcher","Optional tool screens","Reveal Home / onboarding",
        "Power / input initialization","Saved channels / status","Load watch settings",
        "Date / time settings","Radio startup","GPS / diagnostics startup","First Home frame",
        "Loop: hardware / power","Loop: background services","Loop: first LVGL handler",
        "Loop: input / motion / display","Loop: network services","Loop: status / SD detect",
        "Loop: cooperative jobs","Loop: final LVGL handler","Loop: scheduler wait",
        "Loop: settling","Rescue display / loop","Startup complete",
        "Loop: power tick","Loop: Wi-Fi manager","Loop: radio policy","Loop: mouse HID",
        "Loop: layout manager","Loop: record mirror","Loop: assist manager",
        "Loop: API / alarm services","Loop: SD detect / mount","Loop: second LVGL handler","Loop: status indicators",
        "Power: USB admission","Power: radio policy","Power: CPU preference",
        "Power: activity initialization","Power: PMU cutoff","Power: PMU key interrupts",
        "Input: edge navigation","Input: PMU callback","Input: sensor callback","Input: Back GPIO interrupt"
    };
    static_assert(sizeof(names)/sizeof(*names)==unsigned(StartupStage::Count),"Startup names");
    return unsigned(s)<unsigned(StartupStage::Count)?names[unsigned(s)]:"Unknown";
}
const char* startup_mode_name(StartupMode m){
    switch(m){case StartupMode::Normal:return "Normal";case StartupMode::Safe:return "Safe";
        case StartupMode::Rescue:return "Rescue";case StartupMode::Recovery:return "Recovery (autostart paused)";default:return "Undetermined";}
}
#ifdef TWATCH_SIMULATOR
void startup_trace_sim_lose_rtc(){rtc={};}
#endif
