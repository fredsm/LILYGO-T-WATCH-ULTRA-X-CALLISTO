#pragma once
#include <stdint.h>
#include <stddef.h>
// Fixed-size, non-sensitive breadcrumbs. UI and storage have independent lanes.
enum class CrashLane:uint8_t { UI, Storage };
struct CrashContext {
    char tool[32],screen[32],stage[48];
    uint32_t uptime_ms,heap,psram,largest,stack;
};
struct CrashReport {
    uint32_t version,sequence,reason;
    char build[65]; // complete SHA-256 source fingerprint + terminator
    CrashContext ui,storage;
    uint32_t checksum;
};
constexpr unsigned crash_history_limit=10;
void crash_boot_capture();
// UI task only, after stable startup; bounded archive work.
void crash_history_service();
void crash_mark(CrashLane lane,const char* tool,const char* screen,const char* stage);
void crash_stage(CrashLane lane,const char* stage);
void crash_storage_done();
void crash_memory(uint32_t heap,uint32_t psram,uint32_t largest,uint32_t stack);
unsigned crash_history_count();
bool crash_history_read(unsigned newest,CrashReport& report);
bool crash_history_clear();
bool crash_history_saved();
const char* crash_reason_name(uint32_t reason);
bool crash_maps_blocked();
void crash_maps_retry();
#ifdef TWATCH_SIMULATOR
void crash_sim_reset(uint32_t reason);
#endif
