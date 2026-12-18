#pragma once
#include <stdint.h>
#include <stddef.h>
#include "lvgl_profile_data.h"
#include "ui_scheduler.h"

// Main-loop operation boundaries, not raw bus transaction timings.
enum class DiagStage : uint8_t {
    Idle, HardwareEvents, Power, Motion, ScanRadio, Web, Console, Network,
    Buttons, GPS, Meshtastic, DetectorSD, Phone, EspNow, LVGL, QspiFlush,
    Pager, ScanResultsSD, NFC, TouchHaptic, RTC, Alarm,
    Battery, SDDetect, Indicators, WardriverSD, ScreenshotSD, CaptivePortal, AirTagSD, FlipperSD, SkimmerSD, EvilTwinSD,
    FlockSD, ThreatRadarSD, HandshakeSD, NFCWrite, NFCMemory, MIFARE, Artwork, Count
};
const char* diagnostics_stage_name(DiagStage stage);
struct DiagTiming { uint32_t last = 0, maximum = 0, count = 0; };
struct DiagStall { uint32_t at = 0, duration = 0; DiagStage stage = DiagStage::Idle; bool recovered = false; };
constexpr unsigned DIAG_HISTORY = 12;
// The Arduino loop task owns LVGL and setup(). Keep one source of truth for
// its allocation, simulator and memory accounting.
constexpr uint32_t UI_STACK_CAPACITY_BYTES = 10 * 1024;
struct UiStackMetrics {
    uint32_t capacity, headroom, peak_used, peak_percent;
    bool sampled;
    const char* status;
};
inline constexpr UiStackMetrics ui_stack_metrics(uint32_t capacity,uint32_t headroom,bool sampled){
    if(!sampled||!capacity||headroom>capacity)return {capacity,0,0,0,false,"Pending"};
    const uint32_t used=capacity-headroom;
    return {capacity,headroom,used,uint32_t(uint64_t(used)*100/capacity),true,
        headroom<1024?"Critical":headroom<=2048?"Warning":"Healthy"};
}
struct SchedulerStats {
    BackgroundProfile profile=BackgroundProfile::Normal;
    uint32_t saving_passes=0, dispatched=0, skipped=0;
    uint32_t waits=0, signals=0, last_wait_ms=0, max_wait_ms=0;
};
struct DiagSnapshot {
    SchedulerStats scheduler;
    bool ready = false, paused = false, stalled = false, cpu_sampling = false;
    bool simulated = false;
    DiagStage active = DiagStage::Idle;
    uint32_t active_ms = 0, ui_gap_ms = 0, max_ui_gap_ms = 0, stalls = 0, uptime_ms = 0;
    uint32_t last_ui_ms = 0, memory_sample_ms = 0;
    uint32_t max_slice_ms = 0, slice_overruns = 0, slices = 0;
    int core0 = -1, core1 = -1;
    uint32_t cpu_mhz = 0, heap = 0, min_heap = 0, largest = 0, psram = 0, ui_stack = 0;
    uint32_t ui_stack_capacity = UI_STACK_CAPACITY_BYTES;
    bool ui_stack_sampled = false; // zero remaining bytes is valid, not pending
    UiStackMetrics stack_metrics() const {return ui_stack_metrics(ui_stack_capacity,ui_stack,ui_stack_sampled);}
    // Actual heap regions, sampled by the existing low-priority telemetry task.
    uint32_t heap_capacity = 0, heap_used = 0, heap_free_blocks = 0;
    uint32_t psram_capacity = 0, psram_used = 0, psram_largest = 0, psram_min = 0;
    // Only redraws during interaction; not an estimate of AMOLED scanout FPS.
    uint32_t scroll_frames = 0, scroll_gap_ms = 0, scroll_max_gap_ms = 0, scroll_slow_gaps = 0;
    uint32_t scroll_render_ms = 0, scroll_max_render_ms = 0;
    // Per redraw: full refresh vs layout/pre-render vs display callbacks.
    uint32_t scroll_refresh_ms=0, scroll_max_refresh_ms=0;
    uint32_t scroll_layout_ms=0, scroll_max_layout_ms=0;
    uint32_t scroll_display_ms=0, scroll_max_display_ms=0;
    uint32_t scroll_other_ms=0, scroll_max_other_ms=0;
    uint32_t scroll_gap_samples=0;
    uint32_t handler_refresh_ms=0, handler_max_refresh_ms=0;
    uint32_t handler_other_ms=0, handler_max_other_ms=0;
    const char* reset_reason = "Unknown";
    DiagTiming timings[static_cast<unsigned>(DiagStage::Count)] = {};
    DiagStall history[DIAG_HISTORY] = {};
    unsigned history_count = 0;
};
void diagnostics_init();
void diagnostics_set_home(const void* home);
const LvglProfile* diagnostics_lvgl_profile(); // UI owner only; bounded PSRAM table
bool diagnostics_lvgl_timer_trace_available();
void diagnostics_pause();
void diagnostics_resume();
void diagnostics_reset();
DiagSnapshot diagnostics_snapshot();
// Copy directly into caller-provided storage; avoids a large UI-stack return value.
void diagnostics_snapshot_into(DiagSnapshot& out);
struct DiagToken { DiagStage previous; uint32_t since; };
DiagToken diagnostics_enter(DiagStage stage);
void diagnostics_exit(DiagToken token);
void diagnostics_scheduler_slice(uint32_t elapsed_ms, unsigned dispatched=0, unsigned skipped=0);
void diagnostics_scheduler_profile(BackgroundProfile profile, bool saving_pass);
void diagnostics_scheduler_wait(uint32_t requested_ms, bool signaled);
void diagnostics_set_interacting(bool active); // UI owner only
void diagnostics_ui_handler(); // replaces lv_task_handler at main-loop boundaries
#ifdef TWATCH_SIMULATOR
void diagnostics_sim_tick();
void diagnostics_sim_set_ui_stack_headroom(uint32_t bytes);
void diagnostics_simulate_stall(DiagStage stage, uint32_t duration);
#endif
class DiagScope {
    DiagToken previous_;
public:
    explicit DiagScope(DiagStage stage) : previous_(diagnostics_enter(stage)) {}
    ~DiagScope() { diagnostics_exit(previous_); }
    DiagScope(const DiagScope&) = delete;
    DiagScope& operator=(const DiagScope&) = delete;
};
#define DIAG_RUN(stage, call) do { DiagScope diagnostic_scope(DiagStage::stage); call; } while (0)
