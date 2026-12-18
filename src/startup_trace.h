#pragma once
#include <stdint.h>

// Dedicated UI-owned startup trace. IDs are persisted; append, never reorder.
enum class StartupStage : uint8_t {
    Core, Board, Display, Splash, Sd, Vault, Layout, Usb, AlarmWeather,
    WatchFace, RadioScreens, ToolLauncher, OptionalScreens, RevealHome,
    PowerInput, SavedStatus, Settings, Timezone, RadioStartup, GpsDiagnostics,
    FirstFrame, LoopHardware, LoopServices, LoopUi, LoopInput, LoopNetwork,
    LoopStatus, LoopJobs, LoopFinalUi, LoopWait, Settling, Rescue, Complete, LoopPower, LoopWifi, LoopRadio, LoopMouse,
    LoopLayout, LoopRecordMirror, LoopAssist, LoopApiAlarm, LoopSd, LoopSecondUi, LoopIndicators,
    PowerUsbPolicy, PowerRadioPolicy, PowerCpuPolicy, PowerActivity, PowerPmuOffTime, PowerPmuIrq,
    PowerEdgeNavigation, PowerPmuEvent, PowerSensorEvent, PowerBackIrq, Count
};
enum class StartupMode : uint8_t { Undetermined, Normal, Safe, Rescue, Recovery };
struct StartupTraceEntry {
    uint32_t attempt, at_ms, reset_reason; // observed on the following boot
    StartupStage stage;
    StartupMode mode;
    uint8_t retained, reserved; // 1 = RTC detail; 0 = durable checkpoint
    char build[65];
};
constexpr unsigned startup_trace_limit=4;
constexpr uint32_t startup_trace_stable_ms=30000;
void startup_trace_begin(uint32_t reset_reason,uint32_t now,const char* build);
void startup_trace_mode(StartupMode mode);
void startup_trace_mark(StartupStage stage,uint32_t now);
// Fine-grained substage: use retained RTC, not another NVS write.
void startup_trace_detail(StartupStage stage,uint32_t now);
bool startup_stage_before_first_frame(StartupStage stage);
// Called only after the whole loop pass, including its wait, returns.
void startup_trace_loop_completed(uint32_t now);
// For intentional retry from the rescue screen, not for normal setup completion.
void startup_trace_complete(uint32_t now);
bool startup_trace_active();
bool startup_trace_saved();
unsigned startup_trace_count();
bool startup_trace_read(unsigned newest,StartupTraceEntry& out);
// Evidence for the immediately preceding attempt only, not an older history entry.
bool startup_trace_previous_interrupted(StartupTraceEntry& out);
const char* startup_stage_name(StartupStage stage);
const char* startup_mode_name(StartupMode mode);
#ifdef TWATCH_SIMULATOR
void startup_trace_sim_lose_rtc();
#endif
