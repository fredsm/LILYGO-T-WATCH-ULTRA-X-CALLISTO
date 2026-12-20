#include "crash_history.h"
#include "fault_recovery.h"
#include "startup_trace.h"
#include "diagnostic_log.h"
#include "firmware_version.h"
#include <Arduino.h>
#include <Preferences.h>
#include "flash_preferences.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <new>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include <esp_attr.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#endif
namespace {
constexpr uint32_t magic=0x434c4732,version=2;
struct Retained {uint32_t magic;char build[65];CrashContext ui,storage;};
// V1 stored only a truncated build fingerprint. Keep those records readable
// without rewriting the existing flash ring during startup.
struct LegacyReport {uint32_t version,sequence,reason;char build[40];CrashContext ui,storage;uint32_t checksum;};
#ifdef TWATCH_SIMULATOR
Retained live{};
std::mutex mux;
using Guard=std::lock_guard<std::mutex>;
#else
RTC_NOINIT_ATTR Retained live;
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
struct Guard{explicit Guard(portMUX_TYPE& m):m(m){portENTER_CRITICAL(&m);}~Guard(){portEXIT_CRITICAL(&m);}portMUX_TYPE& m;};
#endif
CrashReport* history=nullptr;
unsigned count=0;
uint32_t latest_sequence=0;
bool saved=true,blocked=false,initialized=false;
unsigned archive_slot=0;uint32_t archive_at=0;bool archive_started=false,archive_deferred=false;
template<class T> uint32_t hash(const T& r){uint32_t h=2166136261u;auto* p=reinterpret_cast<const uint8_t*>(&r);for(size_t i=0;i<offsetof(T,checksum);++i)h=(h^p[i])*16777619u;return h;}
void copy_text(char* dst,size_t n,const char* src){size_t i=0;if(src)while(i+1<n&&src[i]){dst[i]=src[i];++i;}while(i<n)dst[i++]=0;}
bool terminated(const CrashContext& c){return memchr(c.tool,0,sizeof(c.tool))&&memchr(c.screen,0,sizeof(c.screen))&&memchr(c.stage,0,sizeof(c.stage));}
bool valid(const CrashReport& r){return r.version==version&&r.sequence&&memchr(r.build,0,sizeof(r.build))&&terminated(r.ui)&&terminated(r.storage)&&r.checksum==hash(r);}
void key(unsigned i,char* k){snprintf(k,12,"c%u",i);}
bool persist(const CrashReport& r){Preferences p;if(!p.begin("crashlog",false))return false;char k[12];key((r.sequence-1)%crash_history_limit,k);bool ok=p.putBytes(k,&r,sizeof(r))==sizeof(r);p.end();return ok;}
template<class Store> bool read_record(Store& p,const char* k,CrashReport& r){
    const auto size=p.getBytesLength(k);
    if(size==sizeof(r))return p.getBytes(k,&r,sizeof(r))==sizeof(r)&&valid(r);
    if(size!=sizeof(LegacyReport))return false;
    LegacyReport old{};
    if(p.getBytes(k,&old,sizeof(old))!=sizeof(old)||old.version!=1||!old.sequence||!memchr(old.build,0,sizeof(old.build))||
       !terminated(old.ui)||!terminated(old.storage)||old.checksum!=hash(old))return false;
    r={};r.version=version;r.sequence=old.sequence;r.reason=old.reason;copy_text(r.build,sizeof(r.build),old.build);r.ui=old.ui;r.storage=old.storage;r.checksum=hash(r);return true;
}
void insert(const CrashReport& r){
    if(r.sequence>latest_sequence)latest_sequence=r.sequence;if(!history)return;
    unsigned pos=0;while(pos<count&&history[pos].sequence>r.sequence)++pos;
    if(pos<count&&history[pos].sequence==r.sequence)return;if(pos>=crash_history_limit)return;
    if(count<crash_history_limit)++count;for(unsigned i=count-1;i>pos;--i)history[i]=history[i-1];history[pos]=r;
}
void load(bool read_flash=true){count=0;latest_sequence=0;archive_slot=0;archive_started=false;archive_deferred=!read_flash;if(!history){
#ifdef TWATCH_SIMULATOR
    history=static_cast<CrashReport*>(calloc(crash_history_limit,sizeof(CrashReport)));
#else
    history=static_cast<CrashReport*>(heap_caps_calloc(crash_history_limit,sizeof(CrashReport),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
    }if(!history)saved=false;if(!read_flash){saved=false;return;}Preferences p;if(!p.begin("crashlog",true))return;
    latest_sequence=p.getUInt("seq",0);
    for(unsigned i=0;i<crash_history_limit;++i){char k[12];key(i,k);if(!p.isKey(k))continue;CrashReport r{};if(!read_record(p,k,r)){saved=false;continue;}insert(r);}p.end();}
bool is_maps(const CrashContext& c){return !strcmp(c.tool,"tool:gps/map")&&c.stage[0]&&strncmp(c.stage,"Idle",4)&&strcmp(c.stage,"Ready");}
void capture(uint32_t reason,bool abnormal,const StartupTraceEntry* interrupted=nullptr){
    const bool defer_flash=abnormal&&reason>=4&&reason<=7&&interrupted&&interrupted->reset_reason==reason&&
        (interrupted->stage==StartupStage::CrashCapture||interrupted->stage==StartupStage::RecoveryPolicy);
    saved=true;load(!defer_flash);blocked=false;
    if(abnormal){
#ifdef TWATCH_SIMULATOR
        CALLISTO_LOG(ToolId::SystemDiagnostics, Fatal, AbnormalBoot);
#endif
        CrashReport r{};r.version=version;r.sequence=defer_flash?0:latest_sequence==UINT32_MAX?1:latest_sequence+1;r.reason=reason;
        if(live.magic==magic&&memchr(live.build,0,sizeof(live.build))&&terminated(live.ui)&&terminated(live.storage)){
            memcpy(r.build,live.build,sizeof(r.build));r.ui=live.ui;r.storage=live.storage;
            // Legacy Maps guard remains for old, unclassified reports.
            blocked=reason>=4&&reason<=7&&(is_maps(r.storage)||(is_maps(r.ui)&&strcmp(r.ui.screen,"Download Map Data")))&&
                strcmp(r.storage.screen,"Map index")&&strcmp(r.storage.screen,"Map overlays")&&strcmp(r.storage.screen,"Map waypoints")&&strcmp(r.storage.screen,"Map search builder")&&
                strcmp(r.storage.screen,"Map car history")&&
                strcmp(r.storage.stage,"Scan overlay collections")&&strcmp(r.storage.stage,"Load waypoint collections")&&
                strcmp(r.storage.stage,"List saved waypoint groups")&&strcmp(r.storage.stage,"Read waypoint group");
        }else snprintf(r.build,sizeof(r.build),"Unknown");
        if(interrupted&&interrupted->reset_reason==reason&&startup_stage_before_first_frame(interrupted->stage))blocked=false;
        recovery_boot(true,&r,interrupted);
        if(startup_trace_active())startup_trace_detail(StartupStage::CrashCapture,millis());
        r.checksum=hash(r);const bool written=!defer_flash&&persist(r);saved=saved&&written;if(r.sequence>latest_sequence)latest_sequence=r.sequence;if(history){if(count<crash_history_limit)++count;
        for(unsigned i=count-1;i>0;--i)history[i]=history[i-1];history[0]=r;}
    }else recovery_boot(false,nullptr);
    memset(&live,0,sizeof(live));snprintf(live.build,sizeof(live.build),"%s",TWATCH_BUILD_ID);live.magic=magic;initialized=true;
}
CrashContext& lane(CrashLane l){return l==CrashLane::UI?live.ui:live.storage;}
}
void crash_boot_capture(){if(initialized)return;
#ifdef TWATCH_SIMULATOR
    capture(0,false);
#else
    auto r=esp_reset_reason();StartupTraceEntry previous{};
    const bool interrupted=startup_trace_previous_interrupted(previous);
    capture(uint32_t(r),r==ESP_RST_PANIC||r==ESP_RST_INT_WDT||r==ESP_RST_TASK_WDT||r==ESP_RST_WDT||r==ESP_RST_BROWNOUT||r==ESP_RST_UNKNOWN,interrupted?&previous:nullptr);
#endif
}
void crash_mark(CrashLane l,const char* tool,const char* screen,const char* stage){
    if(!initialized)return;const auto now=millis();
    uint32_t stack=0;
#ifndef TWATCH_SIMULATOR
    if(l==CrashLane::Storage)stack=uxTaskGetStackHighWaterMark(nullptr);
#endif
    Guard g(mux);auto& c=lane(l);
    copy_text(c.tool,sizeof(c.tool),tool);copy_text(c.screen,sizeof(c.screen),screen);
    copy_text(c.stage,sizeof(c.stage),stage);c.uptime_ms=now;
    if(l==CrashLane::Storage)c.stack=stack;
}
void crash_stage(CrashLane l,const char* stage){
    if(!initialized)return;const auto now=millis();
    uint32_t stack=0;
#ifndef TWATCH_SIMULATOR
    if(l==CrashLane::Storage)stack=uxTaskGetStackHighWaterMark(nullptr);
#endif
    Guard g(mux);auto& c=lane(l);copy_text(c.stage,sizeof(c.stage),stage);c.uptime_ms=now;
    if(l==CrashLane::Storage)c.stack=stack;
}
void crash_storage_done(){crash_mark(CrashLane::Storage,"","","Idle");}
void crash_memory(uint32_t heap,uint32_t psram,uint32_t largest,uint32_t stack){
    if(!initialized)return;Guard g(mux);live.ui.heap=heap;live.ui.psram=psram;live.ui.largest=largest;live.ui.stack=stack;
}
unsigned crash_history_count(){return count;}
bool crash_history_read(unsigned newest,CrashReport& r){if(newest>=count)return false;r=history[newest];return true;}
bool crash_history_saved(){return saved;}
void crash_history_service(){
    // Boot capture still uses only RTC/NVS. Archive one slot at a time after
    // the settled startup checkpoint, never in the early recovery path.
    if(!initialized||archive_deferred||startup_trace_active()||archive_slot>=crash_history_limit)return;
    const auto now=millis();if(archive_started&&uint32_t(now-archive_at)<250)return;archive_started=true;archive_at=now;
    Preferences p;if(!p.begin("crashlog",false)){saved=false;return;}
    // The sequence anchor must survive retirement of the old NVS slots.
    if(p.getUInt("seq",0)<latest_sequence&&p.putUInt("seq",latest_sequence)!=sizeof(uint32_t)){saved=false;return;}
    char k[12];key(archive_slot,k);CrashReport local{},archived{};bool present=p.isKey(k);
    if(present&&!read_record(p,k,local)){saved=false;++archive_slot;return;}
    FlashPreferences files;if(!files.begin("crashlog",false))return;
    bool has=files.isKey(k);if(has&&!read_record(files,k,archived)){saved=false;++archive_slot;return;}
    if(!files.good()){saved=false;return;}
    // If the slot already matches, verified on a later boot, the precise
    // legacy report can be retired. A newer NVS crash always wins.
    if(present&&(!has||local.sequence>archived.sequence)){
        if(files.putBytes(k,&local,sizeof(local))!=sizeof(local)){saved=false;return;}insert(local);
    }else if(has){
        insert(archived);
        if(present&&!files.migrated_this_boot(k)&&local.sequence==archived.sequence&&!memcmp(&local,&archived,sizeof(local))&&p.isKey(k)&&!p.remove(k))saved=false;
    }
    ++archive_slot;
}
bool crash_history_clear(){
    Preferences p;if(!p.begin("crashlog",false)){saved=false;return false;}
    FlashPreferences files;if(!files.begin("crashlog",false)){saved=false;return false;}
    bool ok=true;for(unsigned i=0;i<crash_history_limit;++i){char k[12];key(i,k);if(!files.remove(k))ok=false;else if(p.isKey(k)&&!p.remove(k))ok=false;}
    p.end();saved=ok;if(ok){load();archive_slot=crash_history_limit;}return saved;
}
bool crash_maps_blocked(){return blocked;}
void crash_maps_retry(){blocked=false;}
const char* crash_reason_name(uint32_t r){
    switch(r){case 0:return "Unknown";case 1:return "Power on";case 2:return "External reset";case 3:return "Software reset";case 4:return "Panic";case 5:return "Interrupt watchdog";case 6:return "Task watchdog";case 7:return "Watchdog";case 8:return "Deep sleep";case 9:return "Brownout";default:return "Other";}
}
#ifdef TWATCH_SIMULATOR
void crash_sim_reset(uint32_t reason){capture(reason,true);}
#endif
