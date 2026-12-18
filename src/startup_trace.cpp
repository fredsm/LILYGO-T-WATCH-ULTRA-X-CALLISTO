#include "startup_trace.h"
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cstddef>
#include <type_traits>
#include <atomic>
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
Current rtc[2]{};
volatile uint32_t rtc_selected=0;
History rtc_history{};
#else
RTC_NOINIT_ATTR Current rtc[2];
RTC_NOINIT_ATTR volatile uint32_t rtc_selected;
RTC_NOINIT_ATTR History rtc_history;
#endif
Current current{};
History history{};
StartupTraceEntry previous_interrupted{};
bool saved=true,first_pass=false,current_write_failed=false,flash_deferred=false,history_dirty=false;
std::atomic<bool> in_progress{false};
unsigned rtc_slot=0;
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
    // Commit a complete alternate slot before switching the selector. A
    // watchdog during the copy leaves the previously committed slot intact.
    rtc_slot^=1;
    std::memcpy(&rtc[rtc_slot],&current,sizeof(current));
    std::atomic_thread_fence(std::memory_order_release);
    rtc_selected=0x53545200u|rtc_slot;
}
bool restore_rtc(Current& out){
    rtc_slot=(rtc_selected&0xfffffffeu)==0x53545200u?rtc_selected&1:0;
    if(!valid(rtc[rtc_slot]))rtc_slot^=1;
    if(!valid(rtc[rtc_slot]))return false;
    out=rtc[rtc_slot];return true;
}
template<class T> bool put(const char* key,const T& value){
    Preferences p;if(!p.begin("startup-trace",false))return false;
    bool ok=p.putBytes(key,&value,sizeof(value))==sizeof(value);p.end();return ok;
}
void checkpoint(bool final=false){
    update_rtc();
    // If flash refuses a checkpoint, keep recording RTC evidence but
    // don't repeatedly enter the NVS write path on the same boot.
    if(flash_deferred||(current_write_failed&&!final))return;
    const Current durable=current;
    current.entry.stage=StartupStage::TraceWrite;
    // Completion must remain armed until its flash commit returns. If that
    // commit itself crashes, the next boot can avoid the same I/O path.
    current.active=1;update_rtc();
    bool ok=true;
    if(history_dirty){ok=put("history",history);if(ok)history_dirty=false;}
    if(ok)ok=put("current",durable);
    if(!ok){saved=false;current_write_failed=true;}
    current=durable;update_rtc();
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
    // Merge retained and durable evidence newest first; do not duplicate a
    // marker that was already archived before a reset during a flash write.
    unsigned pos=0;while(pos<history.count&&history.entries[pos].attempt>e.attempt)++pos;
    if(pos<history.count&&history.entries[pos].attempt==e.attempt)return;
    if(pos>=startup_trace_limit)return;
    if(history.count<startup_trace_limit)++history.count;
    for(unsigned i=history.count-1;i>pos;--i)history.entries[i]=history.entries[i-1];
    history.entries[pos]=e;
    history.checksum=hash(&history,offsetof(History,checksum));
    rtc_history=history;history_dirty=true;
}
}
void startup_trace_begin(uint32_t reason,uint32_t now,const char* build){
    in_progress.store(true);
    saved=true;first_pass=false;current_write_failed=false;flash_deferred=false;history_dirty=false;settling_since=0;previous_interrupted={};
    Current previous{},durable{};const bool have_rtc=restore_rtc(previous);
    history={};history.magic=history_magic;
    if(valid(rtc_history)){history=rtc_history;history_dirty=true;}
    const bool fatal=reason>=4&&reason<=7;
    flash_deferred=have_rtc&&fatal&&(previous.entry.stage==StartupStage::TraceRead||previous.entry.stage==StartupStage::TraceWrite||previous.entry.stage==StartupStage::RecoveryPolicy);
    // Preserve the previous RTC attempt before arming a new marker; even
    // a reset inside Preferences::begin/read cannot erase that evidence.
    if(have_rtc&&previous.active&&!previous.reserved[0]){auto e=previous.entry;e.reset_reason=reason;e.retained=1;append(e);}
    current={};current.magic=current_magic;current.active=1;current.reserved[0]=1; // provisional until flash reconciled
    current.entry.attempt=have_rtc&&previous.entry.attempt!=UINT32_MAX?previous.entry.attempt+1:1;
    current.entry.stage=StartupStage::TraceRead;current.entry.at_ms=now;
    std::snprintf(current.entry.build,sizeof(current.entry.build),"%s",build?build:"Unknown");update_rtc();
    if(!flash_deferred){
        Preferences p;
        if(p.begin("startup-trace",false)){
            if(p.isKey("current")&&(p.getBytesLength("current")!=sizeof(durable)||
               p.getBytes("current",&durable,sizeof(durable))!=sizeof(durable)||!valid(durable))){durable={};saved=false;}
            History stored{};
            if(p.isKey("history")){
                if(p.getBytesLength("history")!=sizeof(stored)||p.getBytes("history",&stored,sizeof(stored))!=sizeof(stored)||!valid(stored))saved=false;
                else{
                    for(unsigned i=0;i<stored.count;++i)append(stored.entries[i]);
                    // Do not rewrite identical history on completed boots.
                    history_dirty=history.count!=stored.count||std::memcmp(history.entries,stored.entries,history.count*sizeof(StartupTraceEntry));
                }
            }
            p.end();
        }else {saved=false;current_write_failed=true;}
    }else saved=false;
    // A provisional RTC attempt records the immediately preceding actual
    // boot even if the logger reset before learning the flash sequence.
    bool retained=have_rtc&&(!valid(durable)||previous.reserved[0]||previous.entry.attempt>durable.entry.attempt||
        (previous.entry.attempt==durable.entry.attempt&&!std::strcmp(previous.entry.build,durable.entry.build)));
    if(!retained)previous=durable;
    if(retained&&previous.reserved[0]&&valid(durable)&&previous.entry.attempt<=durable.entry.attempt){
        previous.entry.attempt=durable.entry.attempt==UINT32_MAX?1:durable.entry.attempt+1;
    }
    uint32_t attempt=(retained||valid(durable))?previous.entry.attempt:0;
    if(history.count&&history.entries[0].attempt>attempt)attempt=history.entries[0].attempt;
    // A flash-only active marker already present in history was archived
    // on an earlier boot whose replacement write did not complete. It is
    // not new evidence about the immediately preceding reset.
    if(previous.active&&previous.entry.attempt&&(!history.count||previous.entry.attempt>history.entries[0].attempt||
       (retained&&previous.entry.attempt==history.entries[0].attempt))){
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
    // Mode is included in the next major durable checkpoint. Do not add a
    // separate write on the critical recovery-policy path.
    current.entry.mode=mode;update_rtc();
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
        (unsigned(stage)>=unsigned(StartupStage::PowerUsbPolicy)&&unsigned(stage)<=unsigned(StartupStage::ToolLogLoad));
}
void startup_trace_complete(uint32_t now){
    if(!current.active)return;
    current.entry.stage=StartupStage::Complete;current.entry.at_ms=now;current.active=0;
    checkpoint(true);
    in_progress.store(false);
}
void startup_trace_loop_completed(uint32_t now){
    if(!current.active)return;
    if(!first_pass){
        first_pass=true;settling_since=now;
        current.entry.stage=StartupStage::Settling;current.entry.at_ms=now;checkpoint();
    }else if(uint32_t(now-settling_since)>=startup_trace_stable_ms)startup_trace_complete(now);
    else startup_trace_mark(StartupStage::Settling,now);
}
bool startup_trace_active(){return in_progress.load();}
bool startup_trace_saved(){return saved;}
bool startup_trace_flash_deferred(){return flash_deferred;}
unsigned startup_trace_count(){return history.count;}
bool startup_trace_read(unsigned i,StartupTraceEntry& out){
    if(i>=history.count)return false;out=history.entries[i];return true;
}
bool startup_trace_previous_interrupted(StartupTraceEntry& out){
    if(!previous_interrupted.attempt)return false;out=previous_interrupted;return true;
}
bool startup_trace_previous_fault_at(StartupStage stage){
    return previous_interrupted.attempt&&previous_interrupted.stage==stage&&previous_interrupted.reset_reason>=4&&previous_interrupted.reset_reason<=7;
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
        "Input: edge navigation","Input: PMU callback","Input: sensor callback","Input: Back GPIO interrupt",
        "Startup trace: flash read","Startup trace: flash write","Crash history capture","Recovery policy initialization","Tool log initialization"
    };
    static_assert(sizeof(names)/sizeof(*names)==unsigned(StartupStage::Count),"Startup names");
    return unsigned(s)<unsigned(StartupStage::Count)?names[unsigned(s)]:"Unknown";
}
const char* startup_mode_name(StartupMode m){
    switch(m){case StartupMode::Normal:return "Normal";case StartupMode::Safe:return "Safe";
        case StartupMode::Rescue:return "Rescue";case StartupMode::Recovery:return "Recovery (autostart paused)";default:return "Undetermined";}
}
#ifdef TWATCH_SIMULATOR
void startup_trace_sim_lose_rtc(){rtc[0]={};rtc[1]={};rtc_selected=0;rtc_history={};}
void startup_trace_sim_damage_rtc(){rtc[rtc_slot].checksum^=1;}
#endif
