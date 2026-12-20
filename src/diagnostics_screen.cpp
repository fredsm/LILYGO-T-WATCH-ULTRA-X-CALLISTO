#include "diagnostic_log.h"
#include "radio_control.h"
#include "subghz_manager.h"
#include "memory_manager.h"
#include "memory_details_data.h"
#include "tools_screen.h"
#include "wifi_radio_screen.h"
#include "bluetooth_screen.h"
#include "gps_screen.h"
#include "gps_manager.h"
#include "lora_screen.h"
#include "diagnostics_screen.h"
#include "crash_history.h"
#include "startup_trace.h"
#include "fault_recovery.h"
#include "tool_policy.h"
#include "shortcut_registry.h"
#include "quick_controls_screen.h"
#include "map_scope.h"
#include "map_overlay_loader.h"
#include "screen_owner.h"
#include "layout_config.h"
#include "power_manager.h"
#include "ble_link_power.h"
#include "motion_wake.h"
#include "diagnostics_manager.h"
#include "event_manager.h"
#include "gps_service.h"
#include "storage_manager.h"
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "qspi_display.h"
#include "radio_manager.h"
#include "boot_recovery.h"
#include "audio_manager.h"
#include "ui_scroll_busy.h"
#include "nvs_usage.h"
#include <lvgl.h>
#include <Arduino.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <string.h>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
// ESP-IDF 4.4 S3 linker boundaries; weak for other toolchain layouts.
extern "C" {
extern char _data_start[] __attribute__((weak)), _data_end[] __attribute__((weak));
extern char _bss_start[] __attribute__((weak)), _bss_end[] __attribute__((weak));
extern char _iram_start[] __attribute__((weak)), _iram_end[] __attribute__((weak));
}
#endif

namespace {
lv_obj_t *screen=nullptr, *reports_screen=nullptr, *overview_status=nullptr, *status=nullptr, *cpu=nullptr, *ui=nullptr, *memory=nullptr, *memory_tools=nullptr, *ui_stack_report=nullptr,
         *timings=nullptr, *history=nullptr, *sd_report=nullptr, *spi=nullptr, *i2c=nullptr, *qspi=nullptr, *radio=nullptr, *audio=nullptr, *gps=nullptr, *power=nullptr, *motion_report=nullptr, *scheduler_report=nullptr;
lv_timer_t* timer=nullptr;
void show_memory_details(bool from_diagnostics);
lv_obj_t* crash_screen=nullptr;
lv_obj_t *motion_screen=nullptr,*motion_live=nullptr,*motion_action=nullptr,*cycle_report=nullptr;
lv_obj_t *trial_state=nullptr, *trial_action=nullptr, *trial_message=nullptr;
lv_obj_t *trial_results[2]={};
unsigned startup_page=0,crash_page=0;
// Recovery pages are meant to remain usable with low memory. The UI task
// owns this bounded formatting buffer; avoid a 384-byte event-stack array.
void render_crashes(bool confirm=false,const char* feedback=nullptr);
void render_map_recovery(int mode=0);
void render_recovery(unsigned page=0,int confirm=0,const char* feedback=nullptr);
void render_nvs(unsigned page=0);
void show_nvs(){if(!crash_screen)crash_screen=owned_screen_create("Diagnostics","NVS Usage");if(crash_screen){render_nvs();lv_screen_load(crash_screen);}}
void show_recovery(){if(!crash_screen)crash_screen=owned_screen_create("Diagnostics","Recovery Manager");if(!crash_screen)return;render_recovery();lv_screen_load(crash_screen);}
void show_crashes(){if(!crash_screen)crash_screen=owned_screen_create("Diagnostics","Crash History");if(!crash_screen)return;startup_page=crash_page=0;render_crashes();lv_screen_load(crash_screen);}

lv_obj_t* label(lv_obj_t* parent, const char* text, bool heading=false) {
    if(!parent)return nullptr;
    auto* obj=lv_label_create(parent);
    if(!obj)return nullptr;
    lv_obj_set_width(obj,lv_pct(100));
    lv_label_set_long_mode(obj,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(obj,heading?&lv_font_montserrat_20:&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(obj,heading?lv_color_hex(0x62D5F4):lv_color_hex(0xE0E0E0),0);
    lv_label_set_text(obj,text);
    return obj;
}
// These are display-only reports. Live sampling runs independently; do
// not mutate long labels / flex geometry while a finger or momentum is
// moving the page. Explicit baseline/compare buttons still refresh at once.
bool report_update_allowed(){return !ui_scroll_busy();}
bool visible_only=false;
bool report_label_due(lv_obj_t* obj){return obj&&(!visible_only||lv_obj_is_visible(obj));}
void report_text(lv_obj_t* obj,const char* text){
    if(report_label_due(obj)&&strcmp(lv_label_get_text(obj),text))lv_label_set_text(obj,text);
}
void report_format(lv_obj_t* obj,const char* fmt,...){
    if(!report_label_due(obj))return;
    // One reusable PSRAM scratch buffer rather than formatting unchanged
    // values into fresh LVGL text allocations every sampling interval.
    constexpr size_t capacity=2048;
    static char* scratch=nullptr;
    if(!scratch)scratch=static_cast<char*>(tw_memory::allocate(MemoryOwner::Diagnostics,capacity));
    va_list args;va_start(args,fmt);
    if(scratch){
        va_list copy;va_copy(copy,args);
        const int n=vsnprintf(scratch,capacity,fmt,copy);va_end(copy);
        if(n>=0&&size_t(n)<capacity){report_text(obj,scratch);va_end(args);return;}
    }
    va_end(args);
    report_text(obj,scratch?"Report exceeds display buffer":"Report unavailable: low PSRAM");
}
void refresh_visible(void (*refresh)()){
    visible_only=true;refresh();visible_only=false;
}
// UI-owned reusable snapshot, with no internal RAM fallback. All callers
// use it synchronously and never retain references across callbacks.
DiagSnapshot* report_snapshot(){
    static DiagSnapshot* snapshot=nullptr;
    if(!snapshot){auto* mem=tw_memory::allocate(MemoryOwner::Diagnostics,sizeof(DiagSnapshot));if(mem)snapshot=new(mem) DiagSnapshot{};}
    if(snapshot)diagnostics_snapshot_into(*snapshot);
    return snapshot;
}
void refresh_trials(){
    const auto& trials=power_trials();
    const bool active=trials.active();
    report_text(trial_action,!active?"Start battery test":trials.issue()?"Discard invalid test":"Stop battery test");
    if(active)report_format(trial_state,"Smart Power %s | %lu min\n%s",
        trials.enabled()?"On":"Off",(unsigned long)(power_trial_elapsed()/60000),
        trials.issue()?trials.issue():"Running. Return here to stop.");
    else report_format(trial_state,"Smart Power %s | Unplug USB and stop Panel. Run for at least 15 min.",
                       power_save_enabled()?"On":"Off");
    for(unsigned i=0;i<2;++i){
        if(!report_label_due(trial_results[i]))continue;
        const auto& run=trials.result(i!=0);
        if(!run.elapsed){report_format(trial_results[i],"Smart Power %s | No result",i?"On":"Off");continue;}
        char blocker[32],rate[48],initial[40],final_radios[40];
        power_trial_radios(initial,sizeof(initial),run.radios_start);
        power_trial_radios(final_radios,sizeof(final_radios),run.radios_end);
        power_blocks(blocker,sizeof(blocker),run.blocker);
        const int value=run.rate();
        if(value<0)snprintf(rate,sizeof(rate),"Rate needs 1 h and a 2 point drop");
        else snprintf(rate,sizeof(rate),"Est. %d.%d percentage points/h",value/10,value%10);
        report_format(trial_results[i],
            "Smart Power %s | %lu min\n%u%% to %u%% | %s\n"
            "Screen off %lu s | Saving %lu s\nLight sleep %lu s | Wakes %lu\n"
            "Aborts %lu | Glances %lu\nTop blocker %s (%lu s)\nRadios at start: %s\nRadios at end: %s",
            i?"On":"Off",(unsigned long)(run.elapsed/60000),unsigned(run.first),unsigned(run.last),rate,
            (unsigned long)(run.blank/1000),(unsigned long)(run.saving/1000),(unsigned long)(run.light/1000),
            (unsigned long)run.wakes,(unsigned long)run.aborts,(unsigned long)run.glances,
            blocker,(unsigned long)(run.blocked/1000),initial,final_radios);
    }
}
[[gnu::noinline]] void refresh_summary() {
    auto* snap=report_snapshot();if(!snap){report_text(status,"Report unavailable: low PSRAM");return;}const auto& d=*snap;
    const auto& bg=d.scheduler;
    report_format(scheduler_report,
        "Profile: %s\nSaving passes: %lu\nJobs run / skipped: %lu / %lu\n"
        "Idle waits / signals: %lu / %lu\nRequested last / max: %lu / %lu ms",
        background_profile_name(bg.profile),(unsigned long)bg.saving_passes,
        (unsigned long)bg.dispatched,(unsigned long)bg.skipped,
        (unsigned long)bg.waits,(unsigned long)bg.signals,
        (unsigned long)bg.last_wait_ms,(unsigned long)bg.max_wait_ms);
    const auto layout_state=layout_status();
    const char* layout=layout_state.source==LayoutSource::Internal?"Internal flash":layout_state.source==LayoutSource::Backup?"Internal backup":"Embedded defaults";
    report_format(status,"%s%s | Uptime %lu s\nReset: %s\nLayout: %s%s%s",
        d.simulated?"SIMULATED | ":"",!d.ready?"Monitor unavailable":d.paused?"Paused":d.stalled?"STALLED":"Monitoring",
        (unsigned long)(d.uptime_ms/1000),d.reset_reason,layout,layout_state.flash_ready?"":" | FFat unavailable",layout_state.invalid_internal?" | Invalid internal file":"");
}
[[gnu::noinline]] void refresh_cpu(){
    auto* snap=report_snapshot();if(!snap){report_text(cpu,"Report unavailable: low PSRAM");return;}const auto& d=*snap;
    char a[12],b[12];
    if (d.core0<0) snprintf(a,sizeof(a),"N/A"); else snprintf(a,sizeof(a),"%d%%",d.core0);
    if (d.core1<0) snprintf(b,sizeof(b),"N/A"); else snprintf(b,sizeof(b),"%d%%",d.core1);
    const auto gov=cpu_governor_stats();
    char decision[96];
    if(gov.restore_pending) snprintf(decision,sizeof(decision),"Clock restoration pending");
    else if(!gov.running && !cpuAutomaticEnabled()) snprintf(decision,sizeof(decision),"Fixed frequency");
    else if(!gov.running) snprintf(decision,sizeof(decision),"Auto paused/unavailable");
    else if(gov.consecutive_invalid) snprintf(decision,sizeof(decision),"Invalid samples: %lu | Holding frequency",
        (unsigned long)gov.consecutive_invalid);
    else if(!gov.raw_target) snprintf(decision,sizeof(decision),"Awaiting fresh samples");
    else snprintf(decision,sizeof(decision),"Raw %lu | Safe %lu MHz\nDownshift dwell: %lu / %lu ms",
        (unsigned long)gov.raw_target,(unsigned long)gov.safe_target,(unsigned long)gov.lower_ms,(unsigned long)CpuGovernor::downshift_ms);
    report_format(cpu,"Frequency: %lu MHz | %s\nSmart CPU entries/restores: %lu/%lu\nBoosts: %lu | Errors: %lu\nCore 0: %s   Core 1: %s\n%s\nAuto up/down: %lu / %lu\nValid/invalid: %lu / %lu | Guarded: %lu\nClock errors: %lu | Max change: %lu ms\nAuto sampled time (s): 80:%lu 160:%lu 240:%lu",
        (unsigned long)d.cpu_mhz,gov.temporary?"Smart Power":cpuAutomaticEnabled()?"Auto":"Manual",
        (unsigned long)gov.smart_entries,(unsigned long)gov.smart_restores,
        (unsigned long)gov.smart_boosts,(unsigned long)gov.smart_failures,a,b,decision,
        (unsigned long)gov.upshifts,(unsigned long)gov.downshifts,
        (unsigned long)gov.valid_windows,(unsigned long)gov.invalid_windows,(unsigned long)gov.guarded_windows,
        (unsigned long)gov.failed_changes,(unsigned long)gov.max_change_ms,
        (unsigned long)(gov.sampled_ms[0]/1000),(unsigned long)(gov.sampled_ms[1]/1000),(unsigned long)(gov.sampled_ms[2]/1000));
}
[[gnu::noinline]] void refresh_ui(){
    auto* snap=report_snapshot();if(!snap){report_text(ui,"Report unavailable: low PSRAM");return;}const auto& d=*snap;
    const auto events=event_stats();
    report_format(ui,"UI handler: %lu ms\nMax UI gap: %lu ms   Stalls: %lu\nInteraction frames: %lu | Slow gaps (>50 ms): %lu\nFrame gap last / max: %lu / %lu ms\nRender last / max: %lu / %lu ms\nRefresh last / max: %lu / %lu ms\nPre-render layout last: %lu ms\nDisplay callbacks last: %lu ms\nOther refresh work last: %lu ms\nHandler refresh / other max: %lu / %lu ms\nActive: %s\nEvents pending: %u | Coalesced: %lu\nBack edges merged: %lu\nGPS UART backlog peak: %lu B\nJob slice max: %lu ms | Over 4 ms: %lu",
        (unsigned long)d.last_ui_ms,(unsigned long)d.max_ui_gap_ms,(unsigned long)d.stalls,
        (unsigned long)d.scroll_frames,(unsigned long)d.scroll_slow_gaps,(unsigned long)d.scroll_gap_ms,(unsigned long)d.scroll_max_gap_ms,
        (unsigned long)d.scroll_render_ms,(unsigned long)d.scroll_max_render_ms,
        (unsigned long)d.scroll_refresh_ms,(unsigned long)d.scroll_max_refresh_ms,
        (unsigned long)d.scroll_layout_ms,(unsigned long)d.scroll_display_ms,(unsigned long)d.scroll_other_ms,
        (unsigned long)d.handler_max_refresh_ms,(unsigned long)d.handler_max_other_ms,
        diagnostics_stage_name(d.active),events.pending,(unsigned long)events.replaced,
        (unsigned long)events.back_coalesced,(unsigned long)gps_service_backlog(),
        (unsigned long)d.max_slice_ms,(unsigned long)d.slice_overruns);
}
[[gnu::noinline]] void refresh_storage(){
    const auto sd=storage_stats();
    report_format(sd_report,"SD queue: %u | %lu KB%s\nSD done: %lu | Failed: %lu | Rejected: %lu | Cancelled: %lu\nSD merged: %lu | Max job: %lu ms\nSD worker min stack: %lu B\nSD state: %s | Generation: %lu\nSD leases: local %u / USB %u\nUpload reserved: %s | USB handover: %s\nMounts: %lu | Ejects: %lu | Removals: %lu\nPriority advances: %lu\nJobs B/N/I/C: %lu/%lu/%lu/%lu\nSD allocation failures: %lu\nQueue wait avg/max: %lu/%lu ms\nJob avg: %lu ms | Samples: %lu\nPeak queue: %lu jobs / %lu KiB\nShared writes: %llu B / %llu ms\nWrite calls/failures: %lu/%lu\nSD recovery: %s",sd.pending,
        (unsigned long)(sd.queued_bytes/1024),sd.active?" (working)":"",
        (unsigned long)sd.completed,(unsigned long)sd.failed,(unsigned long)sd.rejected,(unsigned long)sd.cancelled,(unsigned long)sd.coalesced,(unsigned long)sd.max_job_ms,(unsigned long)sd.min_stack_bytes,storage_state_name(sd.state),(unsigned long)sd.media_generation,sd.local_users,sd.usb_users,sd.upload_reserved?"yes":"no",sd.usb_handover_pending?"yes":"no",(unsigned long)sd.mounts,(unsigned long)sd.ejects,(unsigned long)sd.removals,(unsigned long)sd.priority_advances,(unsigned long)sd.priority_dispatched[0],(unsigned long)sd.priority_dispatched[1],(unsigned long)sd.priority_dispatched[2],(unsigned long)sd.priority_dispatched[3],(unsigned long)sd.allocation_failures,(unsigned long)(sd.timing_samples?sd.total_wait_ms/sd.timing_samples:0),(unsigned long)sd.max_wait_ms,(unsigned long)(sd.timing_samples?sd.total_job_ms/sd.timing_samples:0),(unsigned long)sd.timing_samples,(unsigned long)sd.peak_pending,(unsigned long)(sd.peak_bytes/1024),(unsigned long long)sd.write_bytes,(unsigned long long)sd.write_elapsed_ms,(unsigned long)sd.write_calls,(unsigned long)sd.write_failures,storage_recovery_reason());
}
[[gnu::noinline]] void refresh_spi(){
    const auto bus=spi_bus_stats();
    char bus_text[480];
    int bytes=snprintf(bus_text,sizeof(bus_text),"Owner: %s | Waiting: %lu\nActive: %lu us",
        bus.active?spi_bus_client_name(bus.owner):"Idle",(unsigned long)bus.waiters,(unsigned long)bus.active_us);
    size_t pos=bytes>0?size_t(bytes):0;
    for(unsigned i=0;i<static_cast<unsigned>(SpiClient::Count) && pos<sizeof(bus_text);++i) {
        const auto& c=bus.clients[i];
        const int n=snprintf(bus_text+pos,sizeof(bus_text)-pos,
            "\n%s: %lu tx | %lu contended | %lu deferred\nMax wait: %lu us | Hold: %lu us",
            spi_bus_client_name(static_cast<SpiClient>(i)),(unsigned long)c.transactions,
            (unsigned long)c.contended,(unsigned long)c.deferred,(unsigned long)c.max_wait_us,(unsigned long)c.max_hold_us);
        if(n<0 || size_t(n)>=sizeof(bus_text)-pos)break;
        pos+=size_t(n);
    }
    report_text(spi,bus_text);
}
[[gnu::noinline]] void refresh_i2c(){
    const auto wire=i2c_bus_stats();
    constexpr size_t wire_capacity=1024;
    auto* wire_text=static_cast<char*>(tw_memory::allocate(MemoryOwner::Diagnostics,wire_capacity));
    if(wire_text){
    int bytes=snprintf(wire_text,wire_capacity,
        "%s | Failures: %lu\nRecovery: %s | Resumed: %lu\nAdmission timeouts: %lu | Active: %lu us",
        wire.cooling?"Cooldown":wire.active?i2c_client_name(i2c_client(wire.address)):"Idle",
        (unsigned long)wire.failures,wire.recovering?"Pending":"OK",(unsigned long)wire.recoveries,
        (unsigned long)wire.admission_timeouts,(unsigned long)wire.active_us);
    size_t pos=bytes>0?size_t(bytes):0;
    for(unsigned i=0;i<static_cast<unsigned>(I2cClient::Count) && pos<wire_capacity;++i){
        const auto& c=wire.clients[i];
        const int n=snprintf(wire_text+pos,wire_capacity-pos,
            "\n%s: %lu tx | %lu NACK | %lu timeout\n%lu other err | %lu deferred\nMax wait: %lu us | Transfer: %lu us",
            i2c_client_name(static_cast<I2cClient>(i)),(unsigned long)c.transactions,
            (unsigned long)c.nacks,(unsigned long)c.timeouts,(unsigned long)c.errors,(unsigned long)c.deferred,
            (unsigned long)c.max_wait_us,(unsigned long)c.max_transfer_us);
        if(n<0 || size_t(n)>=wire_capacity-pos)break;
        pos+=size_t(n);
    }
    report_text(i2c,wire_text);
    tw_memory::release(MemoryOwner::Diagnostics,wire_text,wire_capacity);
    }else report_text(i2c,"I2C detail unavailable: low PSRAM");
}
[[gnu::noinline]] void refresh_display(){
    const auto display=qspi_display_stats();
    report_format(qspi,
        "%s | %s\nFlushes: %lu | Completed: %lu\nDropped: %lu | Commands: %lu\nPaused: %lu | Busy: %lu\nInvalid: %lu | Failed: %lu\nTimeouts: %lu | Errors: %lu | Recovered: %lu\nActive: %lu us | Max wait: %lu us\nMax submit: %lu us | Queued-to-reap: %lu us\nPixel data: %lu KB | DMA staging: %u KB",
        display.enabled?"Async DMA":"Synchronous / simulated",
        display.quarantined?"QUARANTINED":display.pending?"In flight":display.paused?"Paused":display.cooling?"Cooldown":"Idle",
        (unsigned long)display.flushes,(unsigned long)display.completed,(unsigned long)display.dropped,(unsigned long)display.commands,
        (unsigned long)display.dropped_paused,(unsigned long)display.dropped_unavailable,
        (unsigned long)display.dropped_invalid,(unsigned long)display.dropped_failed,
        (unsigned long)display.timeouts,(unsigned long)display.errors,(unsigned long)display.recoveries,
        (unsigned long)display.active_us,(unsigned long)display.max_wait_us,(unsigned long)display.max_submit_us,
        (unsigned long)display.max_transfer_us,(unsigned long)(display.bytes/1024),unsigned(QspiPipeline::capacity/1024));
}
[[gnu::noinline]] void refresh_radio(){
    const auto r=radio_manager_stats();
    report_format(radio,"Job: %s | %lu ms%s\nCompleted: %lu | Rejected: %lu\nLock timeouts: %lu | Driver errors: %lu\nWiFi calls: %lu | Max: %lu us\nBLE calls: %lu | Max: %lu us\nLast failure: %s\nStage: %s (0x%lx)\nFailure RAM: %lu KB free / %lu KB block\n%s\nPrevious startup: %s",
        radio_job_name(r.job),(unsigned long)r.job_ms,r.suspended?" (draining)":"",
        (unsigned long)r.completed,(unsigned long)r.rejected,(unsigned long)r.lock_timeouts,
        (unsigned long)r.failures,(unsigned long)r.wifi_calls,(unsigned long)r.wifi_max_us,
        (unsigned long)r.ble_calls,(unsigned long)r.ble_max_us,
        radio_failure_name(r.last_failure),r.last_stage,(unsigned long)r.last_error,
        (unsigned long)(r.failure_free/1024),(unsigned long)(r.failure_largest/1024),boot_recovery_description(),boot_risk_previous());
}
[[gnu::noinline]] void refresh_gps(){
    const auto g=gps_service_stats();
    const auto gps_power=gps_manager_power_stats();
    char fix_time[32]="Not measured";
    if(gps_power.measured)snprintf(fix_time,sizeof(fix_time),"%lu ms",(unsigned long)gps_power.last_fix_ms);
    report_format(gps,"%s | Stationary: %lu s\nSuspends / restores: %lu / %lu\nLast time to navigation fix: %s\nParser: %s\nBytes: %lu | Sentences: %lu\nBacklog peak: %lu B | Full reads: %lu",
        gps_power.state,(unsigned long)(gps_power.stationary_ms/1000),(unsigned long)gps_power.suspensions,
        (unsigned long)gps_power.restores,fix_time,
        g.worker?"Worker":"Fallback / simulated",(unsigned long)g.bytes,(unsigned long)g.sentences,
        (unsigned long)g.backlog_peak,(unsigned long)g.saturated_reads);
}
[[gnu::noinline]] void refresh_audio(){
    const auto au=audio_stats();
    report_format(audio,"Mic: %s | Speaker: %s%s\nSessions: %lu | Done: %lu | Busy: %lu\nRead/write errors: %lu / %lu\nMax read/write: %lu / %lu us\nBuffer peak: %lu B | Dropped: %lu B\nMax SD write: %lu us",
        audio_client_name(au.mic),audio_client_name(au.speaker),au.suspended?" (draining)":"",
        (unsigned long)au.sessions,(unsigned long)au.completed,(unsigned long)au.rejected,
        (unsigned long)au.read_errors,(unsigned long)au.write_errors,
        (unsigned long)au.max_read_us,(unsigned long)au.max_write_us,
        (unsigned long)au.buffer_peak,(unsigned long)au.dropped_bytes,(unsigned long)au.max_sd_us);
}
[[gnu::noinline]] void refresh_power(){
    const auto p=power_lifecycle_stats();
    char idle[128],drain[128],times[208],history_text[88]={};
    power_blocks(idle,sizeof(idle),p.prior_blocks);
    power_blocks(drain,sizeof(drain),p.last_shutdown_blockers);
    power_blocks(times,sizeof(times),UINT32_MAX,p.blocked_ms);
    for(unsigned i=0;i<p.history_count;++i){
        const auto& point=p.history[i];
        auto n=strlen(history_text);
        snprintf(history_text+n,sizeof(history_text)-n,"%s%d%%%s",i?" ":"",point.percent,point.charging?"+":"");
    }
    const auto link=ble_link_stats();
    char retry[24]="None";
    if(p.wifi_retry_ms!=UINT32_MAX)snprintf(retry,sizeof(retry),"%lu s",(unsigned long)((p.wifi_retry_ms+999)/1000));
    const auto movement=motion_stats();
    char denied[192];power_last_denial(denied,sizeof(denied),p);
    const auto unused=radio_control_idle_stats();
    char suspects[40];power_trial_radios(suspects,sizeof(suspects),unused.last);
    report_format(cycle_report,
        "Awake: %lu s | Saving: %lu s\nAPI timer wakes: %lu | Grouped wakes: %lu\n"
        "Wi-Fi profile time (s)\nNormal %lu | Performance %lu | Saving %lu\n"
        "BLE sampled time (s)\nNormal %lu | Performance %lu | Saving %lu\n"
        "Saving entries: %lu\nCPU sleep attempts: %lu\nCompleted: %lu | Aborted: %lu\n"
        "CPU asleep: %lu s\nMotion CPU wakes: %lu\nMotion screen restores: %lu\n"
        "Blocked periods: %lu\nLast blocked by: %s\nLast sleep error: %d\n"
        "Short sleep bursts: %lu | Frequent wakes: %lu\nLast burst trigger: %s\n"
        "Motion bursts: %lu | Touch low skips: %lu\n"
        "Unclaimed Auto periods: %lu\nLast candidates: %s\nReleased: %lu | Skipped or failed: %lu",
        (unsigned long)(p.awake_ms/1000),(unsigned long)(p.saving_ms/1000),(unsigned long)p.scheduled_wakes,(unsigned long)p.grouped_wakes,
        (unsigned long)(p.wifi_normal_ms/1000),(unsigned long)(p.wifi_performance_ms/1000),(unsigned long)(p.wifi_reduced_ms/1000),
        (unsigned long)(p.ble_normal_ms/1000),(unsigned long)(p.ble_performance_ms/1000),(unsigned long)(p.ble_reduced_ms/1000),
        (unsigned long)p.saving_entries,(unsigned long)p.light_entries,
        (unsigned long)p.light_wakes,(unsigned long)p.light_aborts,(unsigned long)(p.light_ms/1000),
        (unsigned long)p.motion_cpu_wakes,(unsigned long)p.motion_display_restores,
        (unsigned long)p.denied_periods,denied,p.last_sleep_error,
        (unsigned long)p.short_sleep_bursts,(unsigned long)p.frequent_wakes,wake_name(p.burst_source),
        (unsigned long)movement.event_bursts,(unsigned long)p.touch_low_skips,
        (unsigned long)unused.episodes,suspects,(unsigned long)unused.released,(unsigned long)unused.skipped);
    report_format(motion_report,"%s | Last sensor ID: %u\nGlances: %lu\nInterrupt arms: %lu | Failures: %lu"
        "\nIRQ services: %lu | GPIO wakes: %lu\nUnconfirmed wakes: %lu"
        "\nMotion events: %lu | During sleep: %lu\nChecks: %lu | Recoveries: %lu"
        "\nDisplay requests: %lu | Ready: %lu\nPanel start to ready: %lu ms | Max: %lu ms",
        movement.profile,movement.sensor_id,(unsigned long)p.motion_glances,
        (unsigned long)movement.arms,(unsigned long)movement.failures,
        (unsigned long)movement.irq_services,(unsigned long)movement.irq_wakes,
        (unsigned long)movement.unmatched_wakes,(unsigned long)movement.events,
        (unsigned long)movement.sleep_events,(unsigned long)movement.checks,
        (unsigned long)movement.recoveries,(unsigned long)p.motion_display_requests,
        (unsigned long)p.motion_display_restores,(unsigned long)p.motion_panel_ms,(unsigned long)p.motion_panel_max_ms);
    const uint32_t uptime=millis();
    report_format(power,"%s | %s\nPower Saving: %s | Total: %lu s\nIdle delay left: %lu s\nActive owners: %s\nLast idle blockers: %s"
        "\nLoRa RX sleeps: %lu | Wakes: %lu | Errors: %lu"
        "\nNFC: %s | %s"
        "\nBLE: %s | %s | %s"
        "\nLink request: %s | Applied: %s\nInterval: %u x 1.25 ms | Latency: %u"
        "\nAccepted/requests: %lu/%lu | Errors: %lu | Timeouts: %lu"
        "\nBLE idle/restore: %lu/%lu | Slow adverts: %lu\nErrors: %lu | Cooldown: %lu ms"
        "\nWi-Fi: %s (%s) | Last wake: %s"
        "\nMode: %s | Link: %s | Saving: %s | Eligible: %s"
        "\nRequested: %s | Driver: %s"
        "\nConsumer: %s | Last demand: %s"
        "\nNext retry: %s | Last error: %s"
        "\nPerformance: %lu s | Normal: %lu s"
        "\nWi-Fi Power Saving: %lu s | Idle/wake: %lu/%lu"
        "\nListen interval: %u beacons | Cooldown: %lu ms"
        "\nFallbacks: %lu | Hold remaining: %lu s"
        "\nReconnects: %lu | Policy errors: %lu"
        "\nBlocked since boot: %s\nNext: %s in %lu s\nLast wake: %s"
        "\nSleep attempts: %lu | Completed: %lu | Aborts: %lu\nLast CPU sleep: %lu ms"
        "\nCPU asleep: %lu s (%lu%%)\nBattery samples (+ charging): %s"
        "\nLast shutdown drain: %lu ms\nShutdown waited for: %s",
        power_mode_name(p.mode),p.stage==PowerStage::Awake?"Screen on":power_stage_name(p.stage),
        power_save_enabled()?"On":"Off",(unsigned long)(p.saving_ms/1000),
        (unsigned long)(p.idle_remaining/1000),p.owners,idle,
        (unsigned long)p.lora_sleeps,(unsigned long)p.lora_wakes,(unsigned long)p.lora_errors,
        p.nfc_state,p.nfc_consumer,
        p.ble_state,p.ble_consumer,p.ble_operation,
        ble_interval_name(link.requested),ble_interval_name(link.applied),unsigned(link.interval),unsigned(link.latency),
        (unsigned long)link.accepted,(unsigned long)link.requests,(unsigned long)link.failures,(unsigned long)link.timeouts,
        (unsigned long)p.ble_entries,(unsigned long)p.ble_restores,(unsigned long)p.ble_slow_adverts,
        (unsigned long)p.ble_failures,(unsigned long)p.ble_cooldown_ms,
        p.wifi_state,p.wifi_reason,p.wifi_last_wake,
        p.wifi_mode,p.wifi_connected?"Connected":"Down",p.wifi_enabled?"On":"Off",p.wifi_eligible?"Yes":"No",
        p.wifi_requested,p.wifi_actual,p.wifi_consumer,p.wifi_last_demand,retry,p.wifi_last_error,
        (unsigned long)(p.wifi_performance_ms/1000),(unsigned long)(p.wifi_normal_ms/1000),
        (unsigned long)(p.wifi_reduced_ms/1000),
        (unsigned long)p.wifi_reductions,(unsigned long)p.wifi_restores,
        unsigned(p.wifi_listen_beacons),(unsigned long)p.wifi_cooldown_ms,
        (unsigned long)p.wifi_fallbacks,(unsigned long)((p.wifi_fallback_ms+999)/1000),
        (unsigned long)p.wifi_reconnects,(unsigned long)p.wifi_failures,times,
        wake_name(p.next.reason),(unsigned long)(p.next.ms==UINT32_MAX?0:p.next.ms/1000),wake_name(p.last_wake),
        (unsigned long)p.light_entries,(unsigned long)p.light_wakes,(unsigned long)p.light_aborts,
        (unsigned long)p.last_light_ms,(unsigned long)(p.light_ms/1000),
        (unsigned long)(uptime?uint64_t(p.light_ms)*100/uptime:0),p.history_count?history_text:"Pending",
        (unsigned long)p.last_shutdown_ms,drain);
}
[[gnu::noinline]] void refresh_memory(){
    auto* snap=report_snapshot();if(!snap){report_text(memory,"Report unavailable: low PSRAM");report_text(ui_stack_report,"Report unavailable: low PSRAM");return;}const auto& d=*snap;
    if (!d.ready || !d.memory_sample_ms) report_text(memory,"Memory sample pending");
    else report_format(memory,"Internal free: %lu KB\nMinimum free: %lu KB\nLargest block: %lu KB\nFree PSRAM: %lu KB\nMemory sample age: %lu s",
        (unsigned long)(d.heap/1024),(unsigned long)(d.min_heap/1024),
        (unsigned long)(d.largest/1024),(unsigned long)(d.psram/1024),
        (unsigned long)(d.uptime_ms>=d.memory_sample_ms?(d.uptime_ms-d.memory_sample_ms)/1000:0));
    const auto stack=d.stack_metrics();
    if(stack.sampled)report_format(ui_stack_report,"UI stack capacity: %lu B\nPeak usage: %lu B (%lu%%)\nUI stack headroom (minimum): %lu B\nStack status: %s",
        (unsigned long)stack.capacity,(unsigned long)stack.peak_used,(unsigned long)stack.peak_percent,(unsigned long)stack.headroom,stack.status);
    else report_format(ui_stack_report,"UI stack capacity: %lu B\nStack sample pending",(unsigned long)stack.capacity);
    // Tracked explicit PSRAM payloads only, not a fabricated full heap attribution.
    static char* tracked=nullptr;
    constexpr size_t tracked_capacity=1536;
    if(!tracked)tracked=static_cast<char*>(tw_memory::allocate(MemoryOwner::Diagnostics,tracked_capacity));
    if(tracked){
    size_t at=0;uint32_t total=0;
    for(unsigned i=0;i<static_cast<unsigned>(MemoryOwner::Count);++i)total+=tw_memory::stats(static_cast<MemoryOwner>(i)).bytes;
    int written=snprintf(tracked,tracked_capacity,"Tracked PSRAM: %lu KB\nBLE headroom target: 40 KB (%s)\nPSRAM current / peak KB; stack KB; failures",
        (unsigned long)(total/1024),d.simulated?"simulated":d.largest>=tw_memory::radio_block?"available":"low");
    at=written>0?size_t(written):0;
    for(unsigned i=0;i<static_cast<unsigned>(MemoryOwner::Count)&&at<tracked_capacity;++i){
        auto o=static_cast<MemoryOwner>(i);auto m=tw_memory::stats(o);
        if(!m.peak&&!m.failures&&!m.stack)continue;
        written=snprintf(tracked+at,tracked_capacity-at,"\n%s: %lu / %lu; %lu; %lu",tw_memory::name(o),
            (unsigned long)((m.bytes+1023)/1024),(unsigned long)((m.peak+1023)/1024),(unsigned long)(m.stack/1024),(unsigned long)m.failures);
        if(written<0||size_t(written)>=tracked_capacity-at)break;
        at+=size_t(written);
    }
    report_text(memory_tools,tracked);
    }else report_text(memory_tools,"Tracked memory view unavailable");
}
[[gnu::noinline]] void refresh_timings(){
    auto* snap=report_snapshot();if(!snap){report_text(timings,"Report unavailable: low PSRAM");return;}const auto& d=*snap;
    // A compact ranking, excluding idle and not-yet-run operations.
    char text[640]=""; size_t used=0;
    bool picked[static_cast<unsigned>(DiagStage::Count)]={};
    for (unsigned j=0;j<6;++j) {
        unsigned best=0;
        for (unsigned i=1;i<static_cast<unsigned>(DiagStage::Count);++i)
            if (!picked[i] && d.timings[i].count && (!best || d.timings[i].maximum>d.timings[best].maximum)) best=i;
        if (!best) break;
        picked[best]=true;
        int n=snprintf(text+used,sizeof(text)-used,"%s%s: %lu ms max",used?"\n":"",
            diagnostics_stage_name(static_cast<DiagStage>(best)),(unsigned long)d.timings[best].maximum);
        if(n<0 || size_t(n)>=sizeof(text)-used)break;
        used+=size_t(n);
    }
    report_text(timings,used?text:"No samples yet");
    used=0; text[0]=0;
    for(unsigned i=0;i<d.history_count && i<5;++i){
        const auto& r=d.history[i];
        int n=snprintf(text+used,sizeof(text)-used,"%s%lu ms %s at %lu s\n%s",used?"\n\n":"",
            (unsigned long)r.duration,r.recovered?"recovered":"ongoing",
            (unsigned long)(r.at/1000),diagnostics_stage_name(r.stage));
        if(n<0 || size_t(n)>=sizeof(text)-used)break;
        used+=size_t(n);
    }
    report_text(history,used?text:"No stalls >= 100 ms");
}

// Process one bounded report per timer callback, never all reports on the
// input-event call stack. The first pass populates all sections; later
// passes update visible labels only while the user is not scrolling.
struct ReportSection {const char* stage;void (*run)();lv_obj_t** labels[4];};
const ReportSection sections[]={
    {"Report summary",refresh_summary,{&status,&scheduler_report}},{"Battery test",refresh_trials,{&trial_state,&trial_action,&trial_results[0],&trial_results[1]}},
    {"CPU report",refresh_cpu,{&cpu}},{"UI report",refresh_ui,{&ui}},{"Storage report",refresh_storage,{&sd_report}},
    {"SPI report",refresh_spi,{&spi}},{"I2C report",refresh_i2c,{&i2c}},
    {"Display report",refresh_display,{&qspi}},{"Radio report",refresh_radio,{&radio}},
    {"GPS report",refresh_gps,{&gps}},{"Audio report",refresh_audio,{&audio}},
    {"Power report",refresh_power,{&cycle_report,&power,&motion_report}},
    {"Memory report",refresh_memory,{&memory,&ui_stack_report,&memory_tools}},
    {"Timing report",refresh_timings,{&timings,&history}}
};
unsigned section_index=0;
bool initial_reports=true;
void refresh_report_slice(){
    const auto& section=sections[section_index];
    bool due=initial_reports;
    for(auto p:section.labels)if(p&&*p&&lv_obj_is_visible(*p))due=true;
    if(due){
        crash_mark(CrashLane::UI,"Diagnostics","Live System Reports",section.stage);
        if(initial_reports)section.run();else refresh_visible(section.run);
        crash_stage(CrashLane::UI,"Ready");
    }
    if(++section_index==sizeof(sections)/sizeof(*sections)){section_index=0;initial_reports=false;}
}
lv_obj_t *log_screen=nullptr,*source_picker,*level_picker,*filter_picker,*log_status,*log_result;
constexpr unsigned page_size=10;
lv_obj_t* rows[page_size];
uint32_t cursor=0,older=0;
unsigned selected_source(){
    unsigned index=lv_dropdown_get_selected(source_picker);
    return index?index-1:diaglog::Global;
}
void refresh_logs(){
    using namespace diaglog;
    auto state=diaglog::status();
    char text[156];
    if(!state.ready)report_text(log_status,startup_trace_previous_fault_at(StartupStage::ToolLogLoad)?"Tool log paused after startup fault":"Logging unavailable (PSRAM)");
    else {
        snprintf(text,sizeof(text),"%s | %u retained in RAM | %lu overwritten | %lu dropped\n%s",
            cursor?"History":"Live",state.count,(unsigned long)state.overwritten,(unsigned long)state.dropped,
            state.failed?"Flash history unavailable":state.dirty?"Flash update pending":"Flash history: Fatal and Error");
        report_text(log_status,text);
    }
    Record page[page_size+1];
    unsigned n=diaglog::read(page,page_size+1,cursor,selected_source(),Level(1+lv_dropdown_get_selected(filter_picker)));
    older=n>page_size?page[page_size-1].seq:0;
    for(unsigned i=0;i<page_size;++i){
        if(i>=n){report_text(rows[i],!n&&!i?"No matching events":"");continue;}
        auto& r=page[i];
        char detail[80];
        snprintf(text,sizeof(text),"%s / %s\n%s (%lu ms)\nBoot %08lx +%lu ms",
            diaglog::name(r.source),level_name(r.level),diaglog::describe(r,detail,sizeof(detail)),(unsigned long)r.duration,
            (unsigned long)r.session,(unsigned long)r.ms);
        report_text(rows[i],text);
    }
}
void sync_level(){
    unsigned source=selected_source();
    lv_dropdown_set_options(level_picker,source==diaglog::Global?
        "Off\nFatal\nError\nWarning\nInfo\nDebug":"Off\nFatal\nError\nWarning\nInfo\nDebug\nInherit");
    lv_dropdown_set_selected(level_picker,unsigned(diaglog::setting(source)));
}
void show_logs(){
    if(!log_screen){
        log_screen=owned_screen_create("Diagnostics","Tool logging");
        if(!log_screen)return;
        lv_obj_set_style_bg_color(log_screen,lv_color_black(),0);
        lv_obj_set_style_pad_ver(log_screen,44,0);
        lv_obj_set_style_pad_hor(log_screen,32,0);
        lv_obj_set_flex_flow(log_screen,LV_FLEX_FLOW_COLUMN);
        auto button=[](const char* text,lv_event_cb_t cb){
            auto* b=lv_button_create(log_screen);
            lv_obj_set_size(b,lv_pct(100),44);
            auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);
            lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
        };
        auto picker=[](const char* title,const char* options,lv_event_cb_t cb){
            label(log_screen,title,true);
            auto* p=lv_dropdown_create(log_screen);
            lv_obj_set_width(p,lv_pct(100));
            lv_dropdown_set_options(p,options);
            lv_obj_add_event_cb(p,cb,LV_EVENT_VALUE_CHANGED,nullptr);
            return p;
        };
        button("Back to Diagnostics",[](lv_event_t*){diagnostics_screen_show();});
        source_picker=picker("Tool / log filter","Global (all tools)",[](lv_event_t*){
            cursor=0;sync_level();report_text(log_result,"");refresh_logs();
        });
        for(unsigned i=0;i<diaglog::Sources;++i)
            lv_dropdown_add_option(source_picker,diaglog::name(i),LV_DROPDOWN_POS_LAST);
        level_picker=picker("Record through","Off",[](lv_event_t*){report_text(log_result,"Unsaved");});
        button("Save level",[](lv_event_t*){
            bool ok=diaglog::configure(selected_source(),diaglog::Level(lv_dropdown_get_selected(level_picker)));
            sync_level();report_text(log_result,ok?"Saved":"Save failed");
        });
        log_result=label(log_screen,"");
        filter_picker=picker("Show through","Fatal\nError\nWarning\nInfo\nDebug",[](lv_event_t*){cursor=0;refresh_logs();});
        lv_dropdown_set_selected(filter_picker,4);
        button("Latest / Live",[](lv_event_t*){cursor=0;refresh_logs();});
        button("Older entries",[](lv_event_t*){if(older){cursor=older;refresh_logs();}});
        log_status=label(log_screen,"");
        for(auto& row:rows)row=label(log_screen,"");
    }
    cursor=0;sync_level();report_text(log_result,"");refresh_logs();
    lv_obj_scroll_to_y(log_screen,0,LV_ANIM_OFF);
    lv_screen_load(log_screen);
}
void refresh_motion(){
    const auto m=motion_stats();
    char age[32]="None";
    if(m.edges)snprintf(age,sizeof(age),"%lu ms ago",(unsigned long)m.last_edge_age);
    report_text(motion_action,m.testing?"Cancel test":"Test interrupt");
    char tilt[24]="Waiting";
    if(m.sample_valid && !m.testing){
        const float x=m.x,y=m.y,z=m.z;
        if(x*x+y*y+z*z>0)
            snprintf(tilt,sizeof(tilt),"%d deg",int(atan2f(sqrtf(x*x+y*y),fabsf(z))*57.29578f+0.5f));
    }
    char timing[24]="--";
    if(m.test_event_ms!=UINT32_MAX)
        snprintf(timing,sizeof(timing),"%lu ms",(unsigned long)m.test_event_ms);
    report_format(motion_live,
        "%s | Sensor ID %u\n%s\nTest edges / events: %lu / %lu\n"
        "Tilt: %s | XYZ x1000: %d / %d / %d\nGPIO8 edges: %lu | Last: %s\n"
        "Armed edges: %lu | Events: %lu\nSource changes: %lu\nArm to event: %s\n"
        "Delivery: %s",
        m.profile,m.sensor_id,m.test_result,(unsigned long)m.test_edges,(unsigned long)m.test_events,
        tilt,m.x,m.y,m.z,(unsigned long)m.edges,age,(unsigned long)m.armed_edges,(unsigned long)m.events,
        (unsigned long)m.source_changes,timing,m.verified?"Confirmed":"Unverified");
}
void show_motion(){
    if(!motion_screen){
        motion_screen=owned_screen_create("Diagnostics","Motion Diagnostics");
        if(!motion_screen)return;
        lv_obj_set_style_bg_color(motion_screen,lv_color_black(),0);
        lv_obj_set_style_pad_ver(motion_screen,42,0);
        lv_obj_set_style_pad_hor(motion_screen,30,0);
        lv_obj_set_style_pad_row(motion_screen,8,0);
        lv_obj_set_flex_flow(motion_screen,LV_FLEX_FLOW_COLUMN);
        lv_obj_add_event_cb(motion_screen,[](lv_event_t*){motion_test_cancel();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
        auto button=[](const char* text,lv_event_cb_t cb){
            auto* b=lv_button_create(motion_screen);lv_obj_set_size(b,lv_pct(100),44);
            auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);
            lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return l;
        };
        label(motion_screen,"MOTION DIAGNOSTICS",true);
        motion_action=button("Test interrupt",[](lv_event_t*){
            if(motion_stats().testing)motion_test_cancel();else motion_test_start();
            refresh_motion();
        });
        motion_live=label(motion_screen,"");
        label(motion_screen,"Start flat. When prompted, lift to 60-70 deg and hold briefly. Allow up to 8 seconds for the result. Tilt and XYZ pause during the interrupt test.");
        button("Reset interrupt selection",[](lv_event_t*){motion_reset_selection();refresh_motion();});
        button("Back",[](lv_event_t*){diagnostics_screen_back();});
    }
    refresh_motion();lv_obj_scroll_to_y(motion_screen,0,LV_ANIM_OFF);lv_screen_load(motion_screen);
}
void back(lv_event_t*) { diagnostics_screen_back(); }
void create_reports() {
    reports_screen=owned_screen_create("Diagnostics","Live System Reports");
    if(!reports_screen)return;
    lv_obj_add_event_cb(reports_screen,[](lv_event_t*){if(timer)lv_timer_set_period(timer,1000);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_obj_set_style_bg_color(reports_screen,lv_color_black(),0);
    lv_obj_clear_flag(reports_screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* button=lv_button_create(reports_screen); lv_obj_set_size(button,48,38); lv_obj_set_pos(button,56,24);
    auto* arrow=lv_label_create(button); lv_label_set_text(arrow,LV_SYMBOL_LEFT); lv_obj_center(arrow);
    lv_obj_add_event_cb(button,back,LV_EVENT_CLICKED,nullptr);
    auto* title=lv_label_create(reports_screen);lv_label_set_text(title,"LIVE SYSTEM REPORTS");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_set_style_text_color(title,lv_color_white(),0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,25,30);
    auto* body=lv_obj_create(reports_screen);lv_obj_set_size(body,lv_pct(100),lv_pct(100));
    lv_obj_set_height(body,435);lv_obj_align(body,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_set_style_border_width(body,0,0);lv_obj_set_style_bg_opa(body,LV_OPA_TRANSP,0);
    lv_obj_set_style_pad_all(body,16,0);lv_obj_set_style_pad_row(body,10,0);
    lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);
    status=label(body,"Loading...");
    label(body,"POWER CYCLES SINCE BOOT",true);cycle_report=label(body,"Loading...");
    label(body,"BATTERY TEST",true);
    trial_state=label(body,"Loading...");
    auto* toggle=lv_button_create(body);lv_obj_set_size(toggle,lv_pct(100),44);
    trial_action=lv_label_create(toggle);lv_obj_center(trial_action);
    lv_obj_add_event_cb(toggle,[](lv_event_t*){
        report_text(trial_message,power_trial_toggle());refresh_trials();
    },LV_EVENT_CLICKED,nullptr);
    auto* cancel=lv_button_create(body);lv_obj_set_size(cancel,lv_pct(100),44);
    auto* text=lv_label_create(cancel);lv_label_set_text(text,"Cancel current test");lv_obj_center(text);
    lv_obj_add_event_cb(cancel,[](lv_event_t*){
        if(!power_trials().active())return;
        power_trial_cancel();report_text(trial_message,"Cancelled");refresh_trials();
    },LV_EVENT_CLICKED,nullptr);
    trial_message=label(body,"Results reset on reboot");
    for(auto& result:trial_results)result=label(body,"Loading...");
    label(body,"CPU",true);cpu=label(body,"Loading...");
    label(body,"RESPONSIVENESS",true);ui=label(body,"Loading...");
    label(body,"STORAGE WORKER",true);sd_report=label(body,"Loading...");
    label(body,"BACKGROUND SCHEDULER",true);scheduler_report=label(body,"Loading...");
    label(body,"SHARED SPI BUS",true);spi=label(body,"Loading...");
    label(body,"SHARED I2C BUS",true);i2c=label(body,"Loading...");
    label(body,"DISPLAY QSPI DMA",true);qspi=label(body,"Loading...");
    label(body,"RADIO COORDINATION",true);radio=label(body,"Loading...");
    label(body,"GPS SERVICE",true);gps=label(body,"Loading...");
    label(body,"AUDIO SERVICE",true);audio=label(body,"Loading...");
    label(body,"POWER LIFECYCLE",true);power=label(body,"Loading...");
    label(body,"MOTION WAKE",true);motion_report=label(body,"Loading...");
    label(body,"MEMORY",true);memory=label(body,"Loading...");label(body,"UI STACK",true);ui_stack_report=label(body,"Loading...");
    auto* details=lv_button_create(body);lv_obj_set_size(details,lv_pct(100),44);
    auto* details_label=lv_label_create(details);lv_label_set_text(details_label,"Memory Details");lv_obj_center(details_label);
    lv_obj_add_event_cb(details,[](lv_event_t*){show_memory_details(true);},LV_EVENT_CLICKED,nullptr);
    label(body,"TOOL MEMORY (TRACKED)",true);memory_tools=label(body,"Loading...");
    label(body,"SLOWEST OPERATIONS",true);timings=label(body,"Loading...");
    label(body,"RECENT UI STALLS",true);history=label(body,"Loading...");
    label(body,"Operation timings include driver calls and waiting, not raw bus transactions. SPI timings cover bus transactions only. History is held in RAM.");
}
void show_reports(){
    crash_mark(CrashLane::UI,"Diagnostics","Live System Reports","Create report page");
    if(!reports_screen)create_reports();
    if(!reports_screen)return;
    section_index=0;initial_reports=true;
    lv_screen_load(reports_screen);
    if(timer){lv_timer_set_period(timer,150);lv_timer_ready(timer);}
}
void create(){
    crash_mark(CrashLane::UI,"Diagnostics","System Diagnostics","Create overview");
    screen=owned_screen_create("Diagnostics","System Diagnostics");
    if(!screen)return;
    lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* arrow_button=lv_button_create(screen);lv_obj_set_size(arrow_button,48,38);lv_obj_set_pos(arrow_button,56,24);
    auto* arrow=lv_label_create(arrow_button);lv_label_set_text(arrow,LV_SYMBOL_LEFT);lv_obj_center(arrow);
    lv_obj_add_event_cb(arrow_button,back,LV_EVENT_CLICKED,nullptr);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"SYSTEM DIAGNOSTICS");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_set_style_text_color(title,lv_color_white(),0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,25,30);
    auto* body=lv_obj_create(screen);lv_obj_set_size(body,lv_pct(100),435);lv_obj_align(body,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_set_style_border_width(body,0,0);lv_obj_set_style_bg_opa(body,LV_OPA_TRANSP,0);
    lv_obj_set_style_pad_all(body,16,0);lv_obj_set_style_pad_row(body,10,0);lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);
    overview_status=label(body,"");
    auto button=[body](const char* text,lv_event_cb_t cb){
        auto* b=lv_button_create(body);lv_obj_set_size(b,lv_pct(100),44);
        auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
    };
    button("Crash History",[](lv_event_t*){show_crashes();});
    button("Recovery Manager",[](lv_event_t*){show_recovery();});
    button("NVS Usage",[](lv_event_t*){show_nvs();});
    button("Tool logging",[](lv_event_t*){show_logs();});
    button("Live System Reports",[](lv_event_t*){show_reports();});
    button("Motion Diagnostics",[](lv_event_t*){show_motion();});
    button("Memory Details",[](lv_event_t*){show_memory_details(true);});
    timer=lv_timer_create([](lv_timer_t*){
        if(!report_update_allowed())return;
        if(reports_screen&&lv_screen_active()==reports_screen)refresh_report_slice();
        else if(motion_screen&&lv_screen_active()==motion_screen){
            static uint32_t last=0;if(lv_tick_elaps(last)>=1000){last=lv_tick_get();refresh_motion();}
        }else if(log_screen&&lv_screen_active()==log_screen&&!cursor){
            static uint32_t last=0;if(lv_tick_elaps(last)>=1000){last=lv_tick_get();refresh_logs();}
        }
    },1000,nullptr);
}
}
void diagnostics_screen_show(){
    if(!screen)create();
    if(!screen)return;
    char summary[100];
    snprintf(summary,sizeof(summary),"%s | %u recovery entries\nStartup history: %u",recovery_safe_mode()?"Safe Mode":"Normal mode",recovery_count(),startup_trace_count());
    report_text(overview_status,summary);
    lv_screen_load(screen);
}
bool diagnostics_screen_is_active(){return (screen&&lv_screen_active()==screen)||(reports_screen&&lv_screen_active()==reports_screen);}
bool diagnostics_screen_back(){
    if((reports_screen&&lv_screen_active()==reports_screen)||(motion_screen&&lv_screen_active()==motion_screen)||(log_screen&&lv_screen_active()==log_screen)||(crash_screen&&lv_screen_active()==crash_screen)){diagnostics_screen_show();return true;}
    if(!diagnostics_screen_is_active())return false;tools_screen_show();return true;
}

namespace {
unsigned recovery_page=0;
unsigned nvs_page=0;
void render_nvs(unsigned page){
    screen_owner_set(crash_screen,"Diagnostics","NVS Usage");lv_obj_clean(crash_screen);lv_obj_set_style_bg_color(crash_screen,lv_color_black(),0);
    lv_obj_set_style_pad_top(crash_screen,36,0);lv_obj_set_style_pad_bottom(crash_screen,60,0);lv_obj_set_style_pad_hor(crash_screen,30,0);lv_obj_set_style_pad_row(crash_screen,10,0);lv_obj_set_flex_flow(crash_screen,LV_FLEX_FLOW_COLUMN);lv_obj_scroll_to_y(crash_screen,0,LV_ANIM_OFF);
    auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(crash_screen);lv_obj_set_size(b,lv_pct(100),44);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    label(crash_screen,"NVS USAGE",true);button("Back to Diagnostics",[](lv_event_t*){diagnostics_screen_show();});
    auto* report=static_cast<nvs_usage::Report*>(storage_allocate(sizeof(nvs_usage::Report)));if(!report){label(crash_screen,"Memory unavailable; retry.");return;}new(report) nvs_usage::Report{};
    if(!nvs_usage::snapshot(*report)){label(crash_screen,"NVS statistics unavailable");std::free(report);return;}
    char text[96];if(report->entry_stats){snprintf(text,sizeof(text),"Entries: %u used / %u total\n%u free (not bytes)",report->used,report->total,report->free);label(crash_screen,text);}
    label(crash_screen,"Payload sizes exclude NVS overhead. No values are displayed.");
    constexpr unsigned per_page=6;unsigned pages=report->count?(report->count+per_page-1)/per_page:1;nvs_page=page<pages?page:pages-1;
    for(unsigned i=nvs_page*per_page;i<report->count&&i<(nvs_page+1)*per_page;++i){const auto& row=report->rows[i];snprintf(text,sizeof(text),"%s: %lu B (%lu keys)",row.name,(unsigned long)row.bytes,(unsigned long)row.keys);label(crash_screen,text);}
    snprintf(text,sizeof(text),"Page %u / %u%s",nvs_page+1,pages,report->truncated?" (partial)":"");label(crash_screen,text);std::free(report);
    if(nvs_page)button("Previous",[](lv_event_t*){render_nvs(nvs_page-1);});if(nvs_page+1<pages)button("Next",[](lv_event_t*){render_nvs(nvs_page+1);});button("Refresh",[](lv_event_t*){render_nvs(nvs_page);});
}
uint32_t recovery_key=0;
int recovery_owner=-1;
void refresh_recovery_layout(){
    layout_stack_reset();
    tools_screen_apply_layout();
    quick_controls_screen_apply_layout();
}
void render_recovery(unsigned page,int confirm,const char* feedback){
    screen_owner_set(crash_screen,"Diagnostics","Recovery Manager");
    lv_obj_clean(crash_screen);lv_obj_set_style_bg_color(crash_screen,lv_color_black(),0);
    lv_obj_set_style_pad_top(crash_screen,36,0);lv_obj_set_style_pad_bottom(crash_screen,60,0);
    lv_obj_set_style_pad_hor(crash_screen,30,0);lv_obj_set_style_pad_row(crash_screen,10,0);
    lv_obj_set_flex_flow(crash_screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_scroll_to_y(crash_screen,0,LV_ANIM_OFF);
    auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(crash_screen);lv_obj_set_size(b,lv_pct(100),44);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    label(crash_screen,"RECOVERY MANAGER",true);
    button("Back to Diagnostics",[](lv_event_t*){diagnostics_screen_show();});
    const unsigned count=recovery_count();
    recovery_page=count?(page<count?page:count-1):0;
    RecoveryItem item{};recovery_key=recovery_item(recovery_page,item)?item.key:0;
    recovery_owner=tool_catalog_index(item.owner);
    if(confirm==1){
        label(crash_screen,recovery_safe_mode()?"Exit Safe Mode and allow this tool or feature for this boot?":"Allow this tool or feature for this boot?");
        label(crash_screen,"Required owner and parent folder are also allowed for this boot. Other quarantines stay in place. A reset restores trial quarantines.");
        button("Confirm retry",[](lv_event_t*){
            bool ok=recovery_retry(recovery_key,recovery_safe_mode());
            if(ok)refresh_recovery_layout();
            render_recovery(recovery_page,0,ok?"Retry granted. No operation started.":"Retry unavailable. Check Safe Mode or the selected entry.");
        });
    }else if(confirm==2){
        label(crash_screen,"Have you tested this operation successfully? Clear its quarantine? If flash saving fails, it stays cleared until restart.");
        button("Confirm stable",[](lv_event_t*){bool ok=recovery_confirm(recovery_key);if(ok)refresh_recovery_layout();render_recovery(recovery_page,0,!ok?"Release unavailable. Retry the selected entry first.":recovery_saved()?"Quarantine cleared and saved.":"Quarantine cleared for this boot. Flash save failed.");});
    }else if(confirm==3){
        label(crash_screen,"Exit Safe Mode? Suspected tools remain quarantined. Normal automatic startup requires a saved exit and restart.");
        button("Confirm exit",[](lv_event_t*){bool ok=recovery_exit_safe_mode();if(ok)refresh_recovery_layout();render_recovery(0,0,!ok?"Exit unavailable during Startup Recovery.":recovery_saved()?"Safe Mode exited.":"Safe Mode exited for this boot. Flash save failed.");});
    }
    if(confirm){button("Cancel",[](lv_event_t*){render_recovery(recovery_page);});return;}
    label(crash_screen,recovery_safe_mode()?"Safe Mode: optional tools paused":"Normal mode");
    if(feedback)label(crash_screen,feedback);
    if(!recovery_saved()){
        label(crash_screen,"Recovery state not saved. Your current choices remain active; restart may restore previous restrictions.");
        char error[128];snprintf(error,sizeof(error),"Flash: %s",recovery_storage_error());label(crash_screen,error);
        unsigned used=0,free=0,total=0;
        if(recovery_storage_stats(used,free,total)){snprintf(error,sizeof(error),"NVS entries: %u used / %u total\n%u free (not bytes)",used,total,free);label(crash_screen,error);}
        button("Save recovery state",[](lv_event_t*){bool ok=recovery_save();render_recovery(recovery_page,0,ok?"Current recovery state saved.":"Flash save failed. Current choices unchanged.");});
    }
    unsigned trial_count=0;for(unsigned i=0;i<count;++i){RecoveryItem row{};if(recovery_item(i,row)&&row.trial)++trial_count;}
    char info[128];snprintf(info,sizeof(info),"Logged errors this boot: %lu\nQuarantined: %u | Trials: %u",(unsigned long)recovery_error_count(),count-trial_count,trial_count);label(crash_screen,info);
    if(recovery_safe_mode())button("Exit Safe Mode",[](lv_event_t*){render_recovery(recovery_page,3);});
    if(recovery_key){
        snprintf(info,sizeof(info),"%u / %u: %s",recovery_page+1,count,item.name);label(crash_screen,info,true);
        snprintf(info,sizeof(info),"Suspected resets: %u\n%s",unsigned(item.strikes),item.trial?"Trial allowed for this boot":"Quarantined");label(crash_screen,info);
        if(recovery_safe_mode()){
            if(!recovery_rescue_mode())button("Exit Safe Mode & retry",[](lv_event_t*){render_recovery(recovery_page,1);});
        }else{
            if(item.trial){
                if(recovery_owner>=0){
                    auto* owner=tool_catalog_entry(unsigned(recovery_owner));
                    if(item.operation){
                        snprintf(info,sizeof(info),"Feature trial: open %s and use the feature inside it.",owner->label);label(crash_screen,info);
                    }
                    if(tool_catalog_available(unsigned(recovery_owner))){
                        snprintf(info,sizeof(info),"Available in Tools%s and Shortcuts for this boot.",owner->parent?" (in its tool folder)":"");label(crash_screen,info);
                        button("Open trial tool",[](lv_event_t*){
                            const int id=recovery_owner;
                            if(id>=0&&tool_catalog_available(unsigned(id))){tool_launch_clear();tools_screen_show();tool_catalog_open(unsigned(id));}
                        });
                    }else if(!tool_policy_configured_enabled(owner->reference)||(owner->parent&&!tool_policy_configured_enabled(owner->parent))){
                        label(crash_screen,"Tool or its parent is disabled in Tools Manager. Enable it separately.");
                    }else if(!recovery_tool_allowed(owner->reference)||(owner->parent&&!recovery_tool_allowed(owner->parent))){
                        label(crash_screen,"Tool or its parent is separately quarantined. Retry that entry as well.");
                    }else label(crash_screen,"Tool is hidden by the current layout. Unhide its Tools entry in Layout Manager.");
                }
                button("Mark stable",[](lv_event_t*){render_recovery(recovery_page,2);});
            }
            else button("Retry this boot",[](lv_event_t*){render_recovery(recovery_page,1);});
        }
        if(recovery_page)button("Previous",[](lv_event_t*){render_recovery(recovery_page-1);});
        if(recovery_page+1<count)button("Next",[](lv_event_t*){render_recovery(recovery_page+1);});
    }else label(crash_screen,"No tools quarantined.");
    label(crash_screen,"Settings and files are preserved. Last active operation is a clue, not proof of the fault.");
    button("Crash History",[](lv_event_t*){render_crashes();});
}
void render_map_recovery(int mode){
    screen_owner_set(crash_screen,"Diagnostics","Maps Recovery");
    lv_obj_clean(crash_screen);
    auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(crash_screen);lv_obj_set_size(b,lv_pct(100),48);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    label(crash_screen,"MAPS RECOVERY",true);
    label(crash_screen,"No SD required. Files and saved profiles are not deleted.");
    if(mode==1||mode==2||mode==6){
        label(crash_screen,mode==1?"Deselect recorded track collections?":mode==6?"Deselect saved waypoint collections?":"Deselect all active collections?");
        if(mode==1)button("Confirm",[](lv_event_t*){render_map_recovery(maps::recover_map_collections(false)?3:4);});
        else if(mode==6)button("Confirm",[](lv_event_t*){render_map_recovery(maps::recover_map_collections(false,true)?3:4);});
        else button("Confirm",[](lv_event_t*){render_map_recovery(maps::recover_map_collections(true)?3:4);});
    }else if(mode==3){label(crash_screen,"Selection updated. Restart the watch before reopening Maps.");}
    else if(mode==4){label(crash_screen,"Could not change selection safely. Settings left unchanged.");}
    else if(mode==5){label(crash_screen,"Overlay scan setting saved. Restart before reopening Maps.");}
    else{
        label(crash_screen,maps::overlay_recovery_paused()?"Saved overlay scan paused.":"Pause saved overlay scanning to test basemaps alone.");
        if(maps::overlay_recovery_paused())button("Resume overlay scan",[](lv_event_t*){render_map_recovery(maps::overlay_set_recovery_paused(false)?5:4);});
        else button("Pause overlay scan",[](lv_event_t*){render_map_recovery(maps::overlay_set_recovery_paused(true)?5:4);});
        button("Deselect Tracks",[](lv_event_t*){render_map_recovery(1);});
        button("Deselect Waypoints",[](lv_event_t*){render_map_recovery(6);});
        button("Deselect all collections",[](lv_event_t*){render_map_recovery(2);});
    }
    button("Back to Crash History",[](lv_event_t*){render_crashes();});
}
void render_crashes(bool confirm,const char* feedback){
    screen_owner_set(crash_screen,"Diagnostics","Crash History");
    lv_obj_clean(crash_screen);lv_obj_set_style_bg_color(crash_screen,lv_color_black(),0);
    lv_obj_set_style_pad_top(crash_screen,36,0);lv_obj_set_style_pad_bottom(crash_screen,60,0);lv_obj_set_style_pad_hor(crash_screen,30,0);lv_obj_set_style_pad_row(crash_screen,12,0);
    lv_obj_set_flex_flow(crash_screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_scroll_to_y(crash_screen,0,LV_ANIM_OFF);
    auto button=[](const char* text,lv_event_cb_t cb){auto* b=lv_button_create(crash_screen);lv_obj_set_size(b,lv_pct(100),44);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    label(crash_screen,"CRASH HISTORY",true);button("Back to Diagnostics",[](lv_event_t*){diagnostics_screen_show();});
    if(!confirm)button("Recovery Manager",[](lv_event_t*){render_recovery();});
    if(!confirm)button("Maps recovery",[](lv_event_t*){render_map_recovery();});
    if(!crash_history_saved())label(crash_screen,"Crash history flash read/write failed or storage unavailable.");
    if(feedback)label(crash_screen,feedback);
    if(confirm){label(crash_screen,"Delete all stored crash reports?");button("Confirm clear",[](lv_event_t*){bool ok=crash_history_clear();crash_page=0;render_crashes(false,ok?"Crash history cleared.":"Could not clear all crash reports.");});button("Cancel",[](lv_event_t*){render_crashes();});return;}
    label(crash_screen,"INTERRUPTED STARTUPS",true);
    if(!startup_trace_saved())label(crash_screen,"Startup trace flash read/write failed; evidence may be incomplete.");
    if(startup_trace_flash_deferred())label(crash_screen,"Startup trace flash I/O paused for this boot after a flash-path reset. RTC evidence remains active.");
    if(!startup_trace_count())label(crash_screen,"No interrupted startup recorded.");
    if(startup_trace_count()){
        if(startup_page>=startup_trace_count())startup_page=0;
        StartupTraceEntry e{};if(startup_trace_read(startup_page,e)){
        if(auto* item=label(crash_screen,""))lv_label_set_text_fmt(item,"Boot #%lu | %s\n%s\n%s | entered at %lu ms\nCheckpoint: %s\nBuild: %s",
            (unsigned long)e.attempt,startup_mode_name(e.mode),startup_stage_name(e.stage),
            crash_reason_name(e.reset_reason),(unsigned long)e.at_ms,e.retained?"RTC detail":"Internal flash",e.build);
        }
        char pos[48];snprintf(pos,sizeof(pos),"Startup %u of %u",startup_page+1,startup_trace_count());label(crash_screen,pos);
        if(startup_page)button("Newer startup",[](lv_event_t*){--startup_page;render_crashes();});
        if(startup_page+1<startup_trace_count())button("Older startup",[](lv_event_t*){++startup_page;render_crashes();});
    }
    label(crash_screen,"Startup evidence is separate from tool crash reports; clearing crash history preserves it.",true);
    if(!crash_history_count())label(crash_screen,"No recorded abnormal resets.");
    if(crash_history_count()){
        if(crash_page>=crash_history_count())crash_page=0;
        CrashReport r{};if(crash_history_read(crash_page,r)){
        if(auto* heading=label(crash_screen,"",true)){
            if(r.sequence)lv_label_set_text_fmt(heading,"#%lu  %s\nBuild: %s",(unsigned long)r.sequence,crash_reason_name(r.reason),r.build);
            else lv_label_set_text_fmt(heading,"Unsaved reset: %s\nBuild: %s",crash_reason_name(r.reason),r.build);
        }
        if(auto* item=label(crash_screen,""))lv_label_set_text_fmt(item,"UI: %s / %s\nStage: %s\nUptime: %lu ms\nRAM: %lu B | PSRAM: %lu B\nLargest: %lu B | UI stack: %lu B",r.ui.tool,r.ui.screen,r.ui.stage,(unsigned long)r.ui.uptime_ms,(unsigned long)r.ui.heap,(unsigned long)r.ui.psram,(unsigned long)r.ui.largest,(unsigned long)r.ui.stack);
        if(auto* item=label(crash_screen,""))lv_label_set_text_fmt(item,"Storage: %s / %s\nStage: %s\nUptime: %lu ms\nStorage stack: %lu B",r.storage.tool,r.storage.screen,r.storage.stage,(unsigned long)r.storage.uptime_ms,(unsigned long)r.storage.stack);
        }
        char pos[48];snprintf(pos,sizeof(pos),"Crash %u of %u",crash_page+1,crash_history_count());label(crash_screen,pos);
        if(crash_page)button("Newer crash",[](lv_event_t*){--crash_page;render_crashes();});
        if(crash_page+1<crash_history_count())button("Older crash",[](lv_event_t*){++crash_page;render_crashes();});
    }
    label(crash_screen,"Last recorded stages are clues, not confirmed causes. Zero metrics mean unavailable. No SD required.");
    button("Clear crash history",[](lv_event_t*){render_crashes(true);});
}
using namespace memory_details;
lv_obj_t* details_screen=nullptr;
lv_obj_t *internal_label=nullptr,*external_label=nullptr,*component_label=nullptr,*task_label=nullptr,*comparison_label=nullptr;
lv_obj_t* owner_rows[owner_count]{};
bool from_diagnostics=false;
Sample* live=nullptr;
Sample* baseline=nullptr;
bool baseline_valid=false;
MemoryOwnerStats* last_rows=nullptr;
uint32_t baseline_revision=0,rendered_revision=0;
constexpr uint32_t physical_sram=512*1024;
constexpr uint32_t physical_psram=8*1024*1024;

#ifndef TWATCH_SIMULATOR
Region heap_region(uint32_t caps){
    multi_heap_info_t info{};
    heap_caps_get_info(&info,caps);
    Region r{};
    r.capacity=heap_caps_get_total_size(caps);
    r.used=info.total_allocated_bytes;r.free=info.total_free_bytes;
    r.largest=info.largest_free_block;r.minimum=info.minimum_free_bytes;
    return r;
}
uint32_t linked_size(const char* first,const char* last){
    auto a=reinterpret_cast<uintptr_t>(first),b=reinterpret_cast<uintptr_t>(last);
    return a&&b>=a?uint32_t(b-a):0;
}
#endif
bool sample(Sample& out){
    auto* snap=report_snapshot();if(!snap)return false;const auto& d=*snap;
    out.uptime=d.uptime_ms;
    // Record control state for before/after tests; these are not driver bytes.
    out.controls=(wifi_radio_screen_is_powered()?1:0)|(bluetooth_screen_is_powered()?2:0)|
        (gps_screen_is_powered()?4:0)|(sx1262_powered()?8:0);
#ifndef TWATCH_SIMULATOR
    out.internal=heap_region(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    out.external=heap_region(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    // Deliberately illustrative; never label simulated numbers as device data.
    out.internal={};out.internal.capacity=320*1024;out.internal.free=d.heap;
    out.internal.used=remainder(out.internal.capacity,out.internal.free);
    out.internal.largest=d.largest;out.internal.minimum=d.min_heap;
    out.external={};out.external.capacity=physical_psram;out.external.free=d.psram;
    out.external.used=remainder(out.external.capacity,out.external.free);
    out.external.largest=0;out.external.minimum=0;
#endif
    for(unsigned i=0;i<owner_count;++i)out.owners[i]=tw_memory::stats(static_cast<MemoryOwner>(i));
    return out.internal.capacity!=0;
}
Sample* alloc_sample(){
    auto* p=tw_memory::allocate(MemoryOwner::Other,sizeof(Sample));
    return p?new(p) Sample{}:nullptr;
}
unsigned kb(uint32_t bytes){return bytes/1024;}
const char* on(uint8_t flags,unsigned bit){return flags&bit?"on":"off";}
void refresh_details(){
    if(!live)live=alloc_sample();
    if(!last_rows)last_rows=static_cast<MemoryOwnerStats*>(tw_memory::allocate(MemoryOwner::Other,sizeof(MemoryOwnerStats)*owner_count));
    if(!live||!sample(*live)){
        report_text(internal_label,"Memory sample unavailable");return;
    }
    const auto& in=live->internal;const auto& ex=live->external;
    auto* snap=report_snapshot();if(!snap){report_text(internal_label,"Memory sample unavailable");return;}const auto& d=*snap;
    const uint32_t accounted_stack=tracked_stack(*live),accounted_psram=tracked_psram(*live);
    report_format(internal_label,
        "%sPhysical SRAM: 512 KiB\nData heap capacity: %u KiB\nUsed heap: %u KiB\nFree heap: %u KiB\nLargest block: %u KiB\nMinimum free: %u KiB\nFree-block dispersion: %u%%\nOutside data heap (approx): %u KiB\nBLE 40 KiB target: %s",
        d.simulated?"SIMULATED DEMO\n":"",kb(in.capacity),kb(in.used),kb(in.free),kb(in.largest),kb(in.minimum),
        fragmentation(in),kb(remainder(physical_sram,in.capacity)),in.largest>=tw_memory::radio_block?"available":"low");
#ifdef TWATCH_SIMULATOR
    report_format(external_label,"Physical PSRAM: 8 MiB\nHeap capacity: %u KiB\nUsed: %u KiB | Free: %u KiB\nLargest/minimum: simulated unavailable",
        kb(ex.capacity),kb(ex.used),kb(ex.free));
#else
    report_format(external_label,"Physical PSRAM: 8 MiB\nHeap capacity: %u KiB\nUsed: %u KiB | Free: %u KiB\nLargest block: %u KiB\nMinimum free: %u KiB",
        kb(ex.capacity),kb(ex.used),kb(ex.free),kb(ex.largest),kb(ex.minimum));
#endif
    const uint32_t core_stacks=d.ui_stack_capacity+(storage_stats().worker?8192:0)+(gps_service_stats().worker?3072:0);
#ifndef TWATCH_SIMULATOR
    const auto dram=linked_size(_data_start,_data_end)+linked_size(_bss_start,_bss_end);
    const auto iram=linked_size(_iram_start,_iram_end);
    report_format(component_label,
        "Linked DRAM data + BSS: %u KiB\nLinked IRAM span: %u KiB\nDisplay DMA staging: 8 KiB (static)\nUI/SD/GPS stack subtotal: %u KiB\nTracked tool stacks: %u KiB\nUnattributed internal heap (est.): %u KiB\nTracked PSRAM payload: %u KiB\nUnattributed PSRAM heap: %u KiB",
        kb(dram),kb(iram),kb(core_stacks),kb(accounted_stack),kb(remainder(in.used,accounted_stack+core_stacks)),
        kb(accounted_psram),kb(remainder(ex.used,accounted_psram)));
#else
    report_format(component_label,"Linked DRAM / IRAM: hardware only\nDisplay DMA staging: 8 KiB (firmware)\nUI/SD/GPS stack subtotal: %u KiB\nTracked tool stacks: %u KiB\nUnattributed internal heap (est.): %u KiB\nTracked PSRAM payload: %u KiB\nUnattributed PSRAM heap: %u KiB",
        kb(core_stacks),kb(accounted_stack),kb(remainder(in.used,accounted_stack+core_stacks)),
        kb(accounted_psram),kb(remainder(ex.used,accounted_psram)));
#endif
    const auto stack=d.stack_metrics();
    if(stack.sampled)report_format(task_label,
        "UI / Arduino loop: %u KiB, core 1\nUI stack status: %s\nPeak usage: %lu B (%lu%%)\nUI minimum unused: %lu B\nSD worker: %s (8 KiB, background)\nGPS worker: %s (3 KiB, core 0)\nDiagnostics: 3 + 4 KiB tasks\nPer-tool workers shown below. Full RTOS task enumeration and individual watermarks are not enabled in this Arduino build.",
        kb(stack.capacity),stack.status,(unsigned long)stack.peak_used,(unsigned long)stack.peak_percent,(unsigned long)stack.headroom,storage_stats().worker?"present":"not reported",gps_service_stats().worker?"present":"not reported");
    else report_format(task_label,
        "UI / Arduino loop: %u KiB, core 1\nUI stack sample pending\nSD worker: %s (8 KiB, background)\nGPS worker: %s (3 KiB, core 0)\nDiagnostics: 3 + 4 KiB tasks\nPer-tool workers shown below. Full RTOS task enumeration and individual watermarks are not enabled in this Arduino build.",
        kb(stack.capacity),storage_stats().worker?"present":"not reported",gps_service_stats().worker?"present":"not reported");
    if(baseline_valid){
        report_format(comparison_label,
            "Baseline at %lu s | Now %lu s\nWiFi %s -> %s | BLE %s -> %s\nGPS %s -> %s | LoRa %s -> %s\nInternal used: %+ld B\nInternal free: %+ld B\nLargest internal block: %+ld B\nPSRAM used: %+ld B\nTracked stack: %+ld B\nTracked PSRAM: %+ld B",
            (unsigned long)(baseline->uptime/1000),(unsigned long)(live->uptime/1000),
            on(baseline->controls,1),on(live->controls,1),on(baseline->controls,2),on(live->controls,2),
            on(baseline->controls,4),on(live->controls,4),on(baseline->controls,8),on(live->controls,8),
            (long)delta(in.used,baseline->internal.used),(long)delta(in.free,baseline->internal.free),
            (long)delta(in.largest,baseline->internal.largest),(long)delta(ex.used,baseline->external.used),
            (long)delta(accounted_stack,tracked_stack(*baseline)),(long)delta(accounted_psram,tracked_psram(*baseline)));
    }else report_text(comparison_label,"No baseline captured. Capture one, leave this screen to run a tool or radio, then return to compare.");
    for(unsigned i=0;i<owner_count;++i){
        if(!report_label_due(owner_rows[i]))continue;
        auto owner=static_cast<MemoryOwner>(i);const auto& m=live->owners[i];
        if(last_rows&&rendered_revision==baseline_revision&&lv_label_get_text(owner_rows[i])[0]){
            const auto& old=last_rows[i];
            if(old.bytes==m.bytes&&old.peak==m.peak&&old.stack==m.stack&&old.failures==m.failures&&old.min_stack_free==m.min_stack_free)continue;
        }
        if(last_rows)last_rows[i]=m;
        char headroom[48]="Not measured";
        if(m.min_stack_free!=UINT32_MAX)snprintf(headroom,sizeof(headroom),"%lu B",(unsigned long)m.min_stack_free);
        if(baseline_valid){
            const auto& b=baseline->owners[i];
            report_format(owner_rows[i],"%s\nPSRAM %lu B | Peak %lu B\nStack %lu B | Failures %lu\nMin worker headroom: %s\nDelta PSRAM %+ld B | Stack %+ld B",
                tw_memory::name(owner),(unsigned long)m.bytes,(unsigned long)m.peak,(unsigned long)m.stack,(unsigned long)m.failures,headroom,
                (long)delta(m.bytes,b.bytes),(long)delta(m.stack,b.stack));
        }else report_format(owner_rows[i],"%s\nPSRAM %lu B | Peak %lu B\nStack %lu B | Failures %lu%s\nMin worker headroom: %s",
            tw_memory::name(owner),(unsigned long)m.bytes,(unsigned long)m.peak,(unsigned long)m.stack,(unsigned long)m.failures,
            m.stack?" | Worker active":m.bytes?" | Buffer present":" | No tracked allocation",headroom);
    }
    rendered_revision=baseline_revision;
}
void capture_baseline(){
    if(!baseline)baseline=alloc_sample();
    if(!baseline){lv_label_set_text(comparison_label,"Not enough PSRAM to capture baseline");return;}
    baseline_valid=sample(*baseline);++baseline_revision;
    refresh_details();
}
lv_obj_t* detail_label(const char* value,bool heading=false){
    auto* l=label(details_screen,value,heading);if(l)lv_obj_set_width(l,350);return l;
}
void detail_button(const char* value,lv_event_cb_t cb){
    auto* b=lv_button_create(details_screen);lv_obj_set_size(b,350,44);
    auto* l=lv_label_create(b);lv_label_set_text(l,value);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
void create_details(){
    details_screen=owned_screen_create("Memory Details","Memory Details");
    if(!details_screen)return;
    lv_obj_set_style_bg_color(details_screen,lv_color_black(),0);
    lv_obj_set_style_bg_opa(details_screen,LV_OPA_COVER,0);
    lv_obj_set_style_pad_all(details_screen,0,0);
    lv_obj_set_style_pad_top(details_screen,36,0);lv_obj_set_style_pad_bottom(details_screen,65,0);
    lv_obj_set_style_pad_row(details_screen,12,0);
    lv_obj_set_scroll_dir(details_screen,LV_DIR_VER);lv_obj_set_scrollbar_mode(details_screen,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(details_screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(details_screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    auto* title=detail_label("MEMORY DETAILS",true);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    detail_label("INTERNAL SRAM",true);internal_label=detail_label("");
    detail_label("EXTERNAL PSRAM",true);external_label=detail_label("");
    detail_label("COMPONENT BREAKDOWN",true);component_label=detail_label("");
    detail_label("Unattributed heap includes untracked system, radio, LVGL, drivers, queues, allocator overhead and application allocations. Static and heap figures are separate; compiler and runtime reports are not interchangeable.");
    detail_label("SNAPSHOT COMPARISON",true);
    detail_button("Capture baseline",[](lv_event_t*){capture_baseline();});
    detail_button("Compare now",[](lv_event_t*){refresh_details();});
    detail_button("Clear baseline",[](lv_event_t*){
        if(baseline){baseline->~Sample();tw_memory::release(MemoryOwner::Other,baseline,sizeof(Sample));baseline=nullptr;}
        baseline_valid=false;++baseline_revision;refresh_details();
    });
    comparison_label=detail_label("");
    detail_label("TASK STACKS",true);task_label=detail_label("");
    detail_label("TRACKED TOOL ALLOCATIONS",true);
    detail_label("Stack bytes are active reservations; minimum headroom is sampled by workers at exit. A zero stack does not mean a tool is stopped. Buffers may be retained for history.");
    for(unsigned i=0;i<owner_count;++i)owner_rows[i]=detail_label("");
    lv_timer_create([](lv_timer_t*){if(memory_details_screen_is_active()&&report_update_allowed())refresh_visible(refresh_details);},3000,nullptr);
}
void show_memory_details(bool from_diag){
    from_diagnostics=from_diag;
    if(!details_screen)create_details();
    if(!details_screen)return;
    screen_owner_set(details_screen,from_diag?"Diagnostics":"Memory Details","Memory Details");
    lv_screen_load(details_screen);lv_obj_scroll_to_y(details_screen,0,LV_ANIM_OFF);refresh_details();
}
}
void memory_details_screen_show(){show_memory_details(false);}
bool memory_details_screen_is_active(){return details_screen&&lv_screen_active()==details_screen;}
bool memory_details_screen_back(){
    if(!memory_details_screen_is_active())return false;
    if(from_diagnostics)diagnostics_screen_show();else tools_screen_show();
    return true;
}
