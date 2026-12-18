#include "diagnostic_log.h"
#include "task_policy.h"
#include "diagnostics_manager.h"
#include "crash_history.h"
#include "screen_owner.h"
#include "cpu_load_sampler.h"
#include "event_manager.h"
#include "memory_manager.h"
#include "tools_screen.h"
#include "settings_screen.h"
#include "diagnostics_screen.h"
#include <new>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>
#ifdef TWATCH_SIMULATOR
#include "sim/mock/hardware.hpp"
#else
#include <Arduino.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <esp32-hal-cpu.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace {
constexpr uint32_t stall_ms = 100;
constexpr unsigned stages = static_cast<unsigned>(DiagStage::Count);
const char* const names[] = {
    "Idle / scheduling", "PMU / sensor events", "Power manager", "Motion",
    "Wi-Fi / BLE switch", "Web service", "USB console", "Network results",
    "Button navigation", "GPS UART", "Meshtastic / SPI", "Detector logs / SD",
    "Phone BLE", "ESP-NOW", "LVGL handler", "QSPI display flush",
    "Pager / SPI", "Scan results / SD",
    "NFC / SPI", "Touch / haptic", "RTC / I2C", "Alarm", "Battery / I2C",
    "SD detect / mount", "Status indicators", "Wardriver / SD", "Screenshot / SD",
    "Captive portal", "AirTag / SD", "Flipper / SD", "Skimmer / SD", "Evil Twin / SD",
    "Flock / SD", "Threat Radar / SD", "Handshake / SD", "NFC write / SPI", "NFC memory / SPI", "MIFARE / SPI", "Artwork cache"
};
static_assert(sizeof(names)/sizeof(names[0]) == stages, "stage names");
DiagSnapshot state;
LvglProfile* lvgl_profile=nullptr;
const void* home_root=nullptr;
LvglScreenTag previous_profile_screen=LvglScreenTag::Other;
LvglScreenTag active_profile_screen(){
    if(home_root&&lv_screen_active()==home_root)return LvglScreenTag::Home;
    if(tools_screen_is_active())return LvglScreenTag::Tools;
    if(tool_shortcuts_active())return LvglScreenTag::Shortcuts;
    if(recent_tools_active())return LvglScreenTag::Recent;
    if(settings_screen_is_active())return LvglScreenTag::Settings;
    if(memory_details_screen_is_active())return LvglScreenTag::Memory;
    if(diagnostics_screen_is_active())return LvglScreenTag::Diagnostics;
    if(tools_manager_is_active())return LvglScreenTag::ToolsManager;
    return LvglScreenTag::Other;
}
uint32_t boot_ms = 0, last_ui = 0, stage_since = 0;
DiagToken flush_token{DiagStage::Idle, 0};
bool in_flush = false;
bool interaction_active=false, rendered=false, frame_seen=false;
uint32_t previous_frame_ms=0, render_start_ms=0, refresh_start_ms=0;
uint64_t flush_start_us=0, frame_display_us=0;
bool refresh_seen=false;
uint32_t handler_refresh_ms=0;
DiagStage longest_stage = DiagStage::Idle;
uint32_t longest_stage_ms = 0, stall_culprit_ms = 0;
#ifdef TWATCH_SIMULATOR
struct Guard {};
uint32_t simulated_stack_headroom=4096;
uint32_t now_ms() { return lv_tick_get(); }
uint64_t now_us() { return uint64_t(lv_tick_get())*1000; }
#else
portMUX_TYPE state_mux = portMUX_INITIALIZER_UNLOCKED;
struct Guard {
    Guard() { portENTER_CRITICAL(&state_mux); }
    ~Guard() { portEXIT_CRITICAL(&state_mux); }
};
TaskHandle_t monitor = nullptr, ui_task = nullptr;
uint32_t now_ms() { return uint32_t(esp_timer_get_time() / 1000); }
uint64_t now_us() { return esp_timer_get_time(); }
#endif

void render_event(lv_event_t* e){
    const auto code=lv_event_get_code(e);
    if(code==LV_EVENT_REFR_START){refresh_seen=true;refresh_start_ms=now_ms();frame_display_us=0;rendered=false;return;}
    if(code==LV_EVENT_RENDER_START){rendered=true;render_start_ms=now_ms();return;}
    const auto now=now_ms();
    const bool had_refresh=refresh_seen;refresh_seen=false;
    if(had_refresh)handler_refresh_ms+=now-refresh_start_ms;
    if(!rendered)return; // no dirty pixels
    rendered=false;
    if(!interaction_active)return;
    const auto tag=active_profile_screen();
    Guard lock;
    if(!state.ready||state.paused)return;
    ++state.scroll_frames;
    state.scroll_render_ms=now-render_start_ms;
    if(state.scroll_render_ms>state.scroll_max_render_ms)state.scroll_max_render_ms=state.scroll_render_ms;
    state.scroll_refresh_ms=had_refresh?now-refresh_start_ms:state.scroll_render_ms;
    state.scroll_layout_ms=had_refresh?render_start_ms-refresh_start_ms:0;
    state.scroll_display_ms=uint32_t(frame_display_us/1000);
    const uint32_t accounted=state.scroll_layout_ms+state.scroll_display_ms;
    state.scroll_other_ms=state.scroll_refresh_ms>accounted?state.scroll_refresh_ms-accounted:0;
    if(state.scroll_refresh_ms>state.scroll_max_refresh_ms)state.scroll_max_refresh_ms=state.scroll_refresh_ms;
    if(state.scroll_layout_ms>state.scroll_max_layout_ms)state.scroll_max_layout_ms=state.scroll_layout_ms;
    if(state.scroll_display_ms>state.scroll_max_display_ms)state.scroll_max_display_ms=state.scroll_display_ms;
    if(state.scroll_other_ms>state.scroll_max_other_ms)state.scroll_max_other_ms=state.scroll_other_ms;
    if(frame_seen){
        const auto gap=now-previous_frame_ms;
        ++state.scroll_gap_samples;
        state.scroll_gap_ms=gap;
        if(gap>state.scroll_max_gap_ms)state.scroll_max_gap_ms=gap;
        if(gap>50)++state.scroll_slow_gaps;
    }
    if(lvgl_profile){
        lvgl_profile->frame(tag,state.scroll_refresh_ms,state.scroll_layout_ms,state.scroll_display_ms,state.scroll_other_ms,
                            frame_seen&&tag==previous_profile_screen,now-previous_frame_ms);
        previous_profile_screen=tag;
    }
    previous_frame_ms=now;frame_seen=true;
}

void timing(DiagStage stage, uint32_t duration) {
    auto& t = state.timings[static_cast<unsigned>(stage)];
    t.last = duration;
    if (duration > t.maximum) t.maximum = duration;
    ++t.count;
    if (stage != DiagStage::Idle && duration > longest_stage_ms) {
        longest_stage = stage;
        longest_stage_ms = duration;
    }
}
void add_stall(uint32_t at, uint32_t gap, DiagStage stage) {
    for (unsigned i = DIAG_HISTORY - 1; i > 0; --i) state.history[i] = state.history[i-1];
    state.history[0].at=at; state.history[0].duration=gap;
    state.history[0].stage=stage; state.history[0].recovered=false;
    if (state.history_count < DIAG_HISTORY) ++state.history_count;
    ++state.stalls;
    state.stalled = true;
}
void observe(uint32_t now, bool completed) {
    if (!state.ready || state.paused) return;
    const uint32_t gap = now - last_ui;
    state.uptime_ms = now - boot_ms;
    state.ui_gap_ms = gap;
    state.active_ms = now - stage_since;
    if (gap > state.max_ui_gap_ms) state.max_ui_gap_ms = gap;
    if (gap >= stall_ms) {
        DiagStage culprit = state.active;
        uint32_t culprit_ms = now - stage_since;
        if (culprit == DiagStage::Idle || longest_stage_ms > culprit_ms) {
            culprit = longest_stage;
            culprit_ms = longest_stage_ms;
        }
        if (!state.stalled) {
            add_stall(last_ui - boot_ms, gap, culprit);
            stall_culprit_ms = culprit_ms;
        } else if (culprit != DiagStage::Idle && culprit_ms > stall_culprit_ms) {
            // Keep the more specific flush attribution if its enclosing LVGL
            // handler is only marginally longer than the observed transfer.
            if (!(state.history[0].stage == DiagStage::QspiFlush &&
                  culprit == DiagStage::LVGL && culprit_ms - stall_culprit_ms <= 20)) {
                state.history[0].stage = culprit;
                stall_culprit_ms = culprit_ms;
            }
        }
        state.history[0].duration = gap;
    }
    if (completed) {
        if (state.stalled) state.history[0].recovered = true;
        state.stalled = false;
        last_ui = now;
        state.ui_gap_ms = 0;
        longest_stage_ms = stall_culprit_ms = 0;
        longest_stage = DiagStage::Idle;
    }
}
void flush_event(lv_event_t* e) {
    if (lv_event_get_code(e) == LV_EVENT_FLUSH_START ||
        lv_event_get_code(e) == LV_EVENT_FLUSH_WAIT_START) {
        if (!in_flush) { flush_start_us=now_us();flush_token = diagnostics_enter(DiagStage::QspiFlush); in_flush = true; }
    } else if (in_flush) {
        if(refresh_seen)frame_display_us+=now_us()-flush_start_us;
        diagnostics_exit(flush_token);
        in_flush = false;
    }
}

#ifndef TWATCH_SIMULATOR
const char* reset_name() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "Power on";
        case ESP_RST_SW: return "Software reset";
        case ESP_RST_PANIC: return "Panic";
        case ESP_RST_INT_WDT: return "Interrupt watchdog";
        case ESP_RST_TASK_WDT: return "Task watchdog";
        case ESP_RST_WDT: return "Watchdog";
        case ESP_RST_BROWNOUT: return "Brownout";
        case ESP_RST_DEEPSLEEP: return "Deep sleep wake";
        default: return "Other";
    }
}
void report(const DiagStall& event, bool recovered) {
    char line[140];
    int n = snprintf(line, sizeof(line), "[diag] UI %s %lums | %s\n",
                     recovered ? "recovered" : "stalled",
                     (unsigned long)event.duration, diagnostics_stage_name(event.stage));
    // Best effort; USB CDC can wait despite availableForWrite(). This runs
    // only in the disposable telemetry task, never in the heartbeat monitor.
    if (n > 0 && n < int(sizeof(line)) && Serial.availableForWrite() >= n)
        Serial.write(reinterpret_cast<const uint8_t*>(line), n);
}
// The high-priority heartbeat monitor never prints, allocates heap or
// waits on peripheral/driver mutexes. A separate low-priority telemetry task
// performs potentially blocking SDK heap queries and USB output.
void monitor_task(void*) {
    CpuSamples prev[2] = {cpu_sampler_snapshot(0), cpu_sampler_snapshot(1)};
    uint32_t sample_at = now_ms();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        uint32_t now = now_ms();
        bool paused, sampling;
        {
            Guard lock;
            observe(now_ms(), false);
            paused = state.paused;
            sampling = state.cpu_sampling;
        }
        if (now - sample_at >= 500) {
            uint32_t elapsed = now - sample_at;
            sample_at = now;
            int loads[2] = {-1,-1};
            for (unsigned i=0; i<2; ++i) {
                CpuSamples next = cpu_sampler_snapshot(i);
                if(sampling && !paused)
                    loads[i]=cpu_window_load(prev[i],next,elapsed,configTICK_RATE_HZ);
                prev[i]=next;
            }
            uint32_t mhz=getCpuFrequencyMhz();
            Guard lock;
            state.core0=loads[0]; state.core1=loads[1];
            state.cpu_mhz=mhz;
        }
    }
}
void telemetry_task(void*) {
    const auto heap_capacity=heap_caps_get_total_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    const auto psram_capacity=heap_caps_get_total_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    uint32_t heap_at=now_ms(), logged=0, logged_duration=0;
    bool logged_recovery=false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        uint32_t now=now_ms();
        DiagStall event;
        bool emit=false, paused;
        {
            Guard lock;
            paused=state.paused;
            if (state.history_count) {
                event=state.history[0];
                if (state.stalls!=logged || (event.recovered && !logged_recovery) ||
                    (!event.recovered && event.duration - logged_duration >= 5000)) {
                    logged=state.stalls; logged_duration=event.duration;
                    logged_recovery=event.recovered; emit=true;
                }
            }
        }
        diaglog::service();
        if (paused) continue;
        if (emit) {
            CALLISTO_LOG(ToolId::SystemDiagnostics, Warning, Stall, event.duration);
            report(event,event.recovered);
        }
        if (now-heap_at>=1000) {
            heap_at=now;
            multi_heap_info_t internal{},external{};
            heap_caps_get_info(&internal,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
            heap_caps_get_info(&external,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            uint32_t stack=ui_task ? uxTaskGetStackHighWaterMark(ui_task) : 0;
            Guard lock;
            state.heap=internal.total_free_bytes;state.min_heap=internal.minimum_free_bytes;
            state.largest=internal.largest_free_block;state.heap_used=internal.total_allocated_bytes;
            state.heap_capacity=heap_capacity;state.heap_free_blocks=internal.free_blocks;
            state.psram=external.total_free_bytes;state.psram_used=external.total_allocated_bytes;
            state.psram_capacity=psram_capacity;state.psram_largest=external.largest_free_block;
            state.psram_min=external.minimum_free_bytes;state.ui_stack=stack;
            state.ui_stack_sampled=ui_task!=nullptr;
            state.memory_sample_ms=now-boot_ms;
            crash_memory(state.heap,state.psram,state.largest,state.ui_stack);
        }
    }
}
#else
void mock_metrics() {
    state.core0 = int(sim::hardware.core_load[0]); state.core1 = int(sim::hardware.core_load[1]);
    state.cpu_mhz = sim::hardware.watch.cpu_frequency();
    state.heap=108*1024; state.min_heap=92*1024; state.largest=78*1024;
    state.psram=6*1024*1024; state.ui_stack=simulated_stack_headroom;
    state.ui_stack_sampled=true;
    state.heap_capacity=320*1024;state.heap_used=state.heap_capacity-state.heap;state.heap_free_blocks=3;
    state.psram_capacity=8*1024*1024;state.psram_used=state.psram_capacity-state.psram;
    state.psram_largest=state.psram;state.psram_min=state.psram;
    state.memory_sample_ms=now_ms()-boot_ms;
}
#endif
}

const char* diagnostics_stage_name(DiagStage stage) {
    unsigned i=static_cast<unsigned>(stage);
    return i<stages?names[i]:"Unknown";
}
void diagnostics_set_home(const void* home){home_root=home;screen_owner_set(static_cast<lv_obj_t*>(const_cast<void*>(home)),"","Home");}
const LvglProfile* diagnostics_lvgl_profile(){return lvgl_profile;}
bool diagnostics_lvgl_timer_trace_available(){
#ifdef TWATCH_SIMULATOR
    return false;
#else
    return lvgl_profile!=nullptr;
#endif
}
// The pinned LVGL timer hook captures the callback before it runs, since
// a self-deleting timer must never be dereferenced after its callback.
extern "C" uint32_t twatch_lvgl_timer_begin(){return now_ms();}
extern "C" void twatch_lvgl_timer_end(lv_timer_t* timer,lv_timer_cb_t callback,uint32_t started){
    const uint32_t elapsed=now_ms()-started;
    if(!lvgl_profile||elapsed<LvglProfile::slow_ms)return;
    auto kind=LvglTimerKind::Application;
    auto* display=lv_display_get_default();
    if(display&&timer==lv_display_get_refr_timer(display))kind=LvglTimerKind::Refresh;
    else if(timer==lv_anim_get_timer())kind=LvglTimerKind::Animation;
    else for(auto* input=lv_indev_get_next(nullptr);input;input=lv_indev_get_next(input))
        if(timer==lv_indev_get_read_timer(input)){kind=LvglTimerKind::Input;break;}
    lvgl_profile->timer(active_profile_screen(),kind,reinterpret_cast<uintptr_t>(callback),elapsed);
}
void diagnostics_init() {
    if (state.ready) return;
    crash_boot_capture();
    diaglog::init();
    const uint32_t now=now_ms();
    boot_ms=last_ui=stage_since=now;
    state.ready=true;
#ifdef TWATCH_SIMULATOR
    state.simulated=true; state.cpu_sampling=true; state.reset_reason="Simulated boot";
    mock_metrics();
#else
    state.reset_reason=reset_name();
    state.cpu_sampling=cpu_sampler_begin();
    ui_task=xTaskGetCurrentTaskHandle();
    state.ui_stack_capacity=getArduinoLoopTaskStackSize();
    if (xTaskCreatePinnedToCore(monitor_task,"diagnostics",3072,nullptr,5,&monitor,0)!=pdPASS) {
        state.ready=false;
        diaglog::persistence_unavailable();
        return;
    }
    // If this allocation fails the heartbeat still runs; memory/USB stats
    // remain unavailable. No fatal error during boot.
    if(watch_tasks::start_background(telemetry_task,"diag_telemetry",4096,nullptr)!=pdPASS)
        diaglog::persistence_unavailable();
#endif
    if(!lvgl_profile){auto* mem=tw_memory::allocate(MemoryOwner::Diagnostics,sizeof(LvglProfile));if(mem)lvgl_profile=new(mem)LvglProfile{};}
    auto* display=lv_display_get_default();
    if (display) {
        lv_display_add_event_cb(display,render_event,LV_EVENT_REFR_START,nullptr);
        lv_display_add_event_cb(display,render_event,LV_EVENT_RENDER_START,nullptr);
        lv_display_add_event_cb(display,render_event,LV_EVENT_REFR_READY,nullptr);
        lv_display_add_event_cb(display,flush_event,LV_EVENT_FLUSH_START,nullptr);
        lv_display_add_event_cb(display,flush_event,LV_EVENT_FLUSH_FINISH,nullptr);
        lv_display_add_event_cb(display,flush_event,LV_EVENT_FLUSH_WAIT_START,nullptr);
        lv_display_add_event_cb(display,flush_event,LV_EVENT_FLUSH_WAIT_FINISH,nullptr);
    }
}
DiagToken diagnostics_enter(DiagStage stage) {
    const uint32_t now=now_ms();
    Guard lock;
    DiagToken token{state.active,stage_since};
    if (state.ready) { state.active=stage; stage_since=now; }
    crash_stage(CrashLane::UI,diagnostics_stage_name(stage));
    return token;
}
void diagnostics_exit(DiagToken token) {
    const uint32_t now=now_ms();
    Guard lock;
    if (state.ready && !state.paused) timing(state.active, now-stage_since);
    state.active=token.previous;
    stage_since=token.since;
    crash_stage(CrashLane::UI,diagnostics_stage_name(token.previous));
}
void diagnostics_scheduler_profile(BackgroundProfile profile, bool saving_pass) {
    Guard lock;
    if(!state.ready || state.paused)return;
    state.scheduler.profile=profile;
    if(saving_pass)++state.scheduler.saving_passes;
}
void diagnostics_scheduler_wait(uint32_t requested_ms, bool signaled) {
    Guard lock;
    if(!state.ready || state.paused)return;
    auto& stats=state.scheduler;
    ++stats.waits;
    if(signaled)++stats.signals;
    stats.last_wait_ms=requested_ms;
    if(requested_ms>stats.max_wait_ms)stats.max_wait_ms=requested_ms;
}
void diagnostics_scheduler_slice(uint32_t elapsed_ms, unsigned dispatched, unsigned skipped) {
    Guard lock;
    if(!state.ready || state.paused)return;
    ++state.slices;
    state.scheduler.dispatched+=dispatched;
    state.scheduler.skipped+=skipped;
    if(elapsed_ms>state.max_slice_ms)state.max_slice_ms=elapsed_ms;
    if(elapsed_ms>BackgroundPolicy::sliceMs)++state.slice_overruns;
}
void diagnostics_set_interacting(bool active){
    if(active==interaction_active)return;
    interaction_active=active;frame_seen=false;
}
void diagnostics_ui_handler() {
    if(!ui_task_is_owner())return;
    auto owner=screen_owner_get(lv_screen_active());
    crash_mark(CrashLane::UI,owner.tool,owner.screen,"LVGL handler");
    uint32_t start=now_ms();
    handler_refresh_ms=0;
    { DiagScope scope(DiagStage::LVGL); lv_timer_handler(); }
    uint32_t now=now_ms();
    Guard lock;
    if (!state.ready || state.paused) return;
    state.last_ui_ms=now-start;
    state.handler_refresh_ms=handler_refresh_ms>state.last_ui_ms?state.last_ui_ms:handler_refresh_ms;
    state.handler_other_ms=state.last_ui_ms-state.handler_refresh_ms;
    if(state.handler_refresh_ms>state.handler_max_refresh_ms)state.handler_max_refresh_ms=state.handler_refresh_ms;
    if(state.handler_other_ms>state.handler_max_other_ms)state.handler_max_other_ms=state.handler_other_ms;
    observe(now,true);
}
void diagnostics_pause() {
    Guard lock;
    state.paused=true;
    if (state.stalled) state.history[0].recovered=true;
    state.stalled=false; state.ui_gap_ms=0;
}
void diagnostics_resume() {
    uint32_t now=now_ms();
    Guard lock;
    state.paused=false; last_ui=stage_since=now;
    state.active=DiagStage::Idle; state.ui_gap_ms=0;
    longest_stage_ms=stall_culprit_ms=0; longest_stage=DiagStage::Idle;
}
void diagnostics_reset() {
#ifdef TWATCH_SIMULATOR
    diaglog::init();
    simulated_stack_headroom=4096;
#endif
    uint32_t now=now_ms();
    Guard lock;
    // Only used at mock reboot. Preserve initialized display callbacks.
    const bool ready=state.ready, sim=state.simulated, cpu=state.cpu_sampling;
    const char* reason=state.reset_reason;
    state=DiagSnapshot{};
    if(lvgl_profile)*lvgl_profile=LvglProfile{};
    interaction_active=rendered=frame_seen=refresh_seen=false;
    state.ready=ready; state.simulated=sim; state.cpu_sampling=cpu; state.reset_reason=reason;
    boot_ms=last_ui=stage_since=now;
    longest_stage_ms=stall_culprit_ms=0; longest_stage=DiagStage::Idle;
}
DiagSnapshot diagnostics_snapshot() {
    Guard lock;
    return state;
}
void diagnostics_snapshot_into(DiagSnapshot& out){
    Guard lock;
    out=state;
}
#ifdef TWATCH_SIMULATOR
void diagnostics_sim_set_ui_stack_headroom(uint32_t bytes){simulated_stack_headroom=bytes;}
void diagnostics_sim_tick() {
    diaglog::service();
    Guard lock;
    mock_metrics();
    auto count=state.stalls;
    observe(now_ms(),false);
    if(state.stalls!=count) CALLISTO_LOG(ToolId::SystemDiagnostics, Warning, Stall, state.history[0].duration);
}
void diagnostics_simulate_stall(DiagStage stage, uint32_t duration) {
    if (!state.ready || state.paused || !duration || stage==DiagStage::Count) return;
    // Replay a synthetic stalled interval without freezing SDL or advancing the
    // watch's clock, screen-off timer, or PIN/power state.
    uint32_t now=now_ms();
    Guard lock;
    const auto prior=state.active; const uint32_t prior_since=stage_since;
    state.active=stage; stage_since=last_ui=now;
    observe(now+duration,false);
    if(duration>=stall_ms) CALLISTO_LOG(ToolId::SystemDiagnostics, Warning, Stall, duration);
    timing(stage,duration);
    observe(now+duration,true);
    state.active=prior; stage_since=prior_since; last_ui=now;
    state.uptime_ms=now-boot_ms; state.ui_gap_ms=0; state.active_ms=0;
}
#endif
