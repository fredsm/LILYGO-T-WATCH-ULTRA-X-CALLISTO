#include "crash_history.h"
#include "fault_recovery.h"
#include "startup_trace.h"
#include "diagnostic_log.h"
#include "firmware_version.h"
#include <Arduino.h>
#include <Preferences.h>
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
constexpr uint32_t magic=0x434c4731,version=1;
struct Retained {uint32_t magic;char build[40];CrashContext ui,storage;};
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
bool saved=true,blocked=false,initialized=false;
uint32_t hash(const CrashReport& r){uint32_t h=2166136261u;auto* p=reinterpret_cast<const uint8_t*>(&r);for(size_t i=0;i<offsetof(CrashReport,checksum);++i)h=(h^p[i])*16777619u;return h;}
void copy_text(char* dst,size_t n,const char* src){size_t i=0;if(src)while(i+1<n&&src[i]){dst[i]=src[i];++i;}while(i<n)dst[i++]=0;}
bool terminated(const CrashContext& c){return memchr(c.tool,0,sizeof(c.tool))&&memchr(c.screen,0,sizeof(c.screen))&&memchr(c.stage,0,sizeof(c.stage));}
bool valid(const CrashReport& r){return r.version==version&&r.sequence&&memchr(r.build,0,sizeof(r.build))&&terminated(r.ui)&&terminated(r.storage)&&r.checksum==hash(r);}
void key(unsigned i,char* k){snprintf(k,12,"c%u",i);}
bool persist(const CrashReport& r){Preferences p;if(!p.begin("crashlog",false))return false;char k[12];key((r.sequence-1)%crash_history_limit,k);bool ok=p.putBytes(k,&r,sizeof(r))==sizeof(r);p.end();return ok;}
void load(){count=0;if(!history){
#ifdef TWATCH_SIMULATOR
    history=static_cast<CrashReport*>(calloc(crash_history_limit,sizeof(CrashReport)));
#else
    history=static_cast<CrashReport*>(heap_caps_calloc(crash_history_limit,sizeof(CrashReport),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
    }if(!history){saved=false;return;}Preferences p;if(!p.begin("crashlog",true))return;
    for(unsigned i=0;i<crash_history_limit;++i){char k[12];key(i,k);CrashReport r{};if(p.getBytesLength(k)!=sizeof(r)||p.getBytes(k,&r,sizeof(r))!=sizeof(r)||!valid(r))continue;
        unsigned j=count++;while(j&&history[j-1].sequence<r.sequence){history[j]=history[j-1];--j;}history[j]=r;
    }p.end();}
bool is_maps(const CrashContext& c){return !strcmp(c.tool,"tool:gps/map")&&c.stage[0]&&strncmp(c.stage,"Idle",4)&&strcmp(c.stage,"Ready");}
void capture(uint32_t reason,bool abnormal,const StartupTraceEntry* interrupted=nullptr){
    saved=true;load();blocked=false;
    if(abnormal){
        CALLISTO_LOG(ToolId::SystemDiagnostics, Fatal, AbnormalBoot);
        CrashReport r{};r.version=version;r.sequence=count?history[0].sequence+1:1;r.reason=reason;
        if(live.magic==magic&&memchr(live.build,0,sizeof(live.build))&&terminated(live.ui)&&terminated(live.storage)){
            memcpy(r.build,live.build,sizeof(r.build));r.ui=live.ui;r.storage=live.storage;
            // Legacy Maps guard remains for old, unclassified reports.
            blocked=(is_maps(r.storage)||(is_maps(r.ui)&&strcmp(r.ui.screen,"Download Map Data")))&&
                strcmp(r.storage.screen,"Map index")&&strcmp(r.storage.screen,"Map overlays")&&strcmp(r.storage.screen,"Map waypoints")&&strcmp(r.storage.screen,"Map search builder")&&
                strcmp(r.storage.stage,"Scan overlay collections")&&strcmp(r.storage.stage,"Load waypoint collections")&&
                strcmp(r.storage.stage,"List saved waypoint groups")&&strcmp(r.storage.stage,"Read waypoint group");
        }else snprintf(r.build,sizeof(r.build),"Unknown");
        if(interrupted&&interrupted->reset_reason==reason&&startup_stage_before_first_frame(interrupted->stage))blocked=false;
        recovery_boot(true,&r,interrupted);
        r.checksum=hash(r);saved=persist(r);if(history){if(count<crash_history_limit)++count;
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
bool crash_history_clear(){Preferences p;if(!p.begin("crashlog",false))return false;bool ok=true;for(unsigned i=0;i<crash_history_limit;++i){char k[12];key(i,k);if(p.isKey(k)&&!p.remove(k))ok=false;}p.end();load();saved=ok;return ok;}
bool crash_maps_blocked(){return blocked;}
void crash_maps_retry(){blocked=false;}
const char* crash_reason_name(uint32_t r){
    switch(r){case 0:return "Unknown";case 1:return "Power on";case 2:return "External reset";case 3:return "Software reset";case 4:return "Panic";case 5:return "Interrupt watchdog";case 6:return "Task watchdog";case 7:return "Watchdog";case 8:return "Deep sleep";case 9:return "Brownout";default:return "Other";}
}
#ifdef TWATCH_SIMULATOR
void crash_sim_reset(uint32_t reason){capture(reason,true);}
#endif
