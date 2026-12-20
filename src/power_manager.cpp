#include "vault_manager.h"
#include "vault_screen.h"
#include "idwallet_screen.h"
#include "assist_manager.h"
#include "gps_manager.h"
#include "track_logger.h"
#include "map_screen.h"
#include "car_screen.h"
#include "gps_navigation_screen.h"
#include "adsb_screen.h"
#include "scan_screen.h"
#include "scan_radio.h"
#include "radio_analyze_screen.h"
#include "wifi_manager.h"
#include "radio_control.h"
#include "analyze_screen.h"
#include "bt_analyze_screen.h"
#include "waterfall_screen.h"
#include "camera_screen.h"
#include "esp_now_link.h"
#include "wardriver_screen.h"
#include "nfc_reader_manager.h"
#include "nfc_screen.h"
#include "nfc_emulator.h"
#include "nfc_saved_screen.h"
#include "nfc_write_screen.h"
#include "nfc_memory_screen.h"
#include "subghz_manager.h"
#include "ble_pair_audit.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "ble_spoof_screen.h"
#include "rid_spoof_screen.h"
#include "band_scanner_screen.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include "power_manager.h"
#include "ble_link_power.h"
#include "bluetooth_manager.h"
#include "motion_wake.h"
#include "webpanel.h"
#include "api_client.h"
#include "power_hold.h"
#include "power_lifecycle.h"
#include "radio_manager.h"
#include "radio_power.h"
#include "mouse_hid.h"
#include "audio_manager.h"
#include "storage_manager.h"
#include "map_tile_loader.h"
#include "map_search_builder.h"
#include "spi_bus_manager.h"
#include "alarm.h"
#include "status_cache.h"
#include "timer_screen.h"
#include "stopwatch_screen.h"
#include "settings_screen.h"
#include "usb_sd.h"
#include <WiFi.h>
#include "lora_screen.h"
#include "meshtastic.h"
#include "pager.h"
#include "cpu_governor.h"
#include "cpu_load_sampler.h"
#include "diagnostics_manager.h"
#include "fault_recovery.h"
#include "boot_recovery.h"
#include "startup_trace.h"
#include "crash_history.h"
#include "gps_service.h"
#include "gps_screen.h"
#include "pin_lock_screen.h"
#include "event_manager.h"
#include "timezone.h"
#include "ui_scheduler.h"
#include "esp32-hal-tinyusb.h"
#include <LilyGoLib.h>
#include <lvgl.h>
#include <Preferences.h>
#ifndef TWATCH_SIMULATOR
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <driver/periph_ctrl.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include <esp32s3/rom/usb/usb_persist.h>
#include <esp32s3/rom/usb/chip_usb_dw_wrapper.h>
#include <driver/rtc_io.h>
#include <esp32-hal-cpu.h>
#include <esp_attr.h>
#include <esp_idf_version.h>
#include <esp_timer.h>
#include <esp_freertos_hooks.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <Wire.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_wifi.h>
#include "onboarding.h"
#include "mic_rec.h"
#include "wake_word.h"
#include "mifare.h"
#include "i2c_bus_manager.h"
#include "qspi_display.h"
#include "adsb.h"
#else
#include "sim/screens.hpp"
#include "sim/startup.hpp"
#include "layout_config.h"
#include "tool_policy.h"
#include "layout_remote.h"
#include "tools_screen.h"
#include "quick_controls_screen.h"
#endif

void clock_screen_show();
void clock_screen_get_local_time(struct tm*);
namespace {
PowerHold hold;
uint32_t preferred_cpu_mhz = CPU_DEFAULT_MHZ;
bool cpu_initialized = false;
bool cpu_boot_deferred = false;
CpuGovernor governor;
bool governor_running = false;
// Fixed-clock users borrow the governor on the UI task. No worker or
// timer allocation while a radio may already be using internal SRAM.
struct SmartClock {
    bool active=false, pending=false, boosted=false, sampler_failed=false;
    uint32_t sampled=0, retry=0;
    uint32_t entries=0, restores=0, boosts=0, failures=0;
#ifndef TWATCH_SIMULATOR
    CpuSamples baseline[2]{};
#endif
} smart_clock;
void restore_smart_clock();
int cpu_load[2] = {-1, -1};

#ifndef TWATCH_SIMULATOR
// Frequency changes from the UI and governor worker must never overlap.
StaticSemaphore_t cpu_mutex_storage;
SemaphoreHandle_t cpu_mutex = nullptr;
struct CpuGuard {
    CpuGuard() { if (cpu_mutex) xSemaphoreTakeRecursive(cpu_mutex, portMAX_DELAY); }
    ~CpuGuard() { if (cpu_mutex) xSemaphoreGiveRecursive(cpu_mutex); }
};
#else
struct CpuGuard {};
#endif

PowerOptions options;
bool save_enabled=false;
bool idle_allowed=false, idle_station=false;
// LAN shares the station. Keep full performance through input, screen
// changes and settings updates. AP has no station modem policy to change.
uint32_t panel_checked_at=0;
bool panel_policy_ok=true;
bool panel_performance(uint32_t now,bool force=false){
    if(webpanel_mode()!=PanelMode::Lan)return true;
    if(!force && uint32_t(now-panel_checked_at)<500)return panel_policy_ok;
    panel_checked_at=now;
    panel_policy_ok=radio_power_request(RadioKind::Wifi,RadioPowerAction::Performance,RadioPowerReason::Panel);
    return panel_policy_ok;
}
bool restore_idle(RadioPowerReason why=RadioPowerReason::Input){
    radio_control_idle_reset();
    idle_allowed=false;
    if(why!=RadioPowerReason::Job && why!=RadioPowerReason::Session)restore_smart_clock();
    radio_power_request(RadioKind::Bluetooth,RadioPowerAction::Restore,why);
    wifi_manager_idle_link(false,millis());
    if(webpanel_is_running())return panel_performance(millis());
    return radio_power_request(RadioKind::Wifi,RadioPowerAction::Restore,why);
}

bool valid_cpu_frequency(uint32_t mhz) {
    return mhz == 80 || mhz == 160 || mhz == 240;
}
bool valid_cpu_preference(uint32_t mhz) {
    return mhz == CPU_AUTO || valid_cpu_frequency(mhz);
}
// Caller holds CpuGuard; every attempted hardware change is measured.
void apply_governor_target(uint32_t current,uint32_t wanted) {
    if(wanted==current)return;
    const uint32_t start=millis();
    const bool ok=setCpuFrequency(wanted);
    governor.record_change(current,wanted,ok,uint32_t(millis()-start));
}
void governor_sample(int core0, int core1, uint32_t elapsed_ms) {
    CpuGuard guard;
    if (!smart_clock.active && (!governor_running || preferred_cpu_mhz != CPU_AUTO)) return;
    const uint32_t current = getCpuFrequency();
    if(core0<0 || core0>100 || core1<0 || core1>100 ||
        elapsed_ms<CpuGovernor::min_window_ms || elapsed_ms>CpuGovernor::max_window_ms){
        cpu_load[0]=cpu_load[1]=-1;
        governor.invalid(current); // Hold: never invoke the clock driver on bad samples.
        return;
    }
    cpu_load[0]=core0;cpu_load[1]=core1;
    apply_governor_target(current,governor.evaluate(current,core0,core1,elapsed_ms));
}

#ifdef TWATCH_SIMULATOR
lv_timer_t* governor_timer = nullptr;
uint32_t last_sim_sample_ms=0;
bool prepare_governor() {
    if (governor_timer) return true;
    governor_timer = lv_timer_create([](lv_timer_t*) {
        const uint32_t now=lv_tick_get();
        const auto elapsed=uint32_t(now-last_sim_sample_ms);last_sim_sample_ms=now;
        governor_sample(sim::hardware.core_load[0], sim::hardware.core_load[1],elapsed);
    }, CpuGovernor::window_ms, nullptr);
    if (!governor_timer) return false;
    lv_timer_pause(governor_timer);
    return true;
}
bool start_governor_timer() {
    last_sim_sample_ms=lv_tick_get();
    lv_timer_reset(governor_timer);
    lv_timer_resume(governor_timer);
    return true;
}
void stop_governor_timer() { if (governor_timer) lv_timer_pause(governor_timer); }
#else
// The SDK has PM_ENABLE and runtime stats disabled. Reuse the
// lightweight per-core scheduler samples collected for diagnostics.
TaskHandle_t governor_task = nullptr;
esp_timer_handle_t governor_timer = nullptr;
uint32_t previous_total[2] = {}, previous_busy[2] = {};
int64_t last_sample_us = 0;
void snapshot(unsigned core, uint32_t& total, uint32_t& busy) {
    const auto sample = cpu_sampler_snapshot(core);
    total = sample.total;
    busy = sample.busy;
}
void governor_worker(void*) {
    for (;;) {
        // No polling: an esp_timer callback releases this blocked task.
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        CpuGuard guard;
        if (!governor_running || preferred_cpu_mhz != CPU_AUTO) continue;
        const int64_t now = esp_timer_get_time();
        const int64_t elapsed_us = now - last_sample_us;
        last_sample_us = now;
        const uint32_t elapsed_ms=elapsed_us>0 && elapsed_us<=int64_t(CpuGovernor::max_window_ms)*1000
            ? uint32_t(elapsed_us/1000):0;
        int load[2];
        for (unsigned core=0;core<2;++core) {
            uint32_t total,busy;
            snapshot(core,total,busy);
            load[core]=cpu_window_load({previous_total[core],previous_busy[core]},
                                       {total,busy},elapsed_ms,configTICK_RATE_HZ);
            previous_total[core]=total;previous_busy[core]=busy;
        }
        governor_sample(load[0],load[1],elapsed_ms);
    }
}
bool prepare_governor() {
    if (governor_timer) return true;
    if (!cpu_sampler_begin()) return false;
    esp_timer_create_args_t args = {};
    args.callback = [](void*) { if (governor_task) xTaskNotifyGive(governor_task); };
    args.name = "cpu_governor";
    args.skip_unhandled_events = true;
    if (esp_timer_create(&args, &governor_timer) == ESP_OK &&
        xTaskCreatePinnedToCore(governor_worker, "cpu_governor", 3072,
                               nullptr, tskIDLE_PRIORITY + 8, &governor_task, 1) == pdPASS)
        return true;
    if (governor_timer) { esp_timer_delete(governor_timer); governor_timer = nullptr; }
    return false;
}
bool start_governor_timer() {
    for (unsigned core = 0; core < 2; ++core)
        snapshot(core, previous_total[core], previous_busy[core]);
    last_sample_us = esp_timer_get_time();
    if (esp_timer_start_periodic(governor_timer, CpuGovernor::window_ms * 1000ULL) == ESP_OK)
        return true;
    return false;
}
void stop_governor_timer() {
    if (governor_timer) esp_timer_stop(governor_timer);
}
#endif

void stop_governor() {
    governor_running = false;
    stop_governor_timer();
    governor.reset();
    cpu_load[0] = cpu_load[1] = -1;
}
bool start_governor() {
    if (governor_running) return true;
    governor.reset();
    cpu_load[0] = cpu_load[1] = -1;
    if (!prepare_governor() || !start_governor_timer()) return false;
    governor_running = true;
    return true;
}
void restore_smart_clock(){
    CpuGuard guard;
    auto& c=smart_clock;
    if(!c.active && !c.pending)return;
    if(c.pending && uint32_t(millis()-c.retry)<500)return;
    c.active=false;c.boosted=false;
    governor.reset();
    cpu_load[0]=cpu_load[1]=-1;
    c.pending=getCpuFrequency()!=preferred_cpu_mhz && !setCpuFrequency(preferred_cpu_mhz);
    if(c.pending){++c.failures;c.retry=millis();}
    else ++c.restores;
}

void smart_clock_tick(uint32_t now,bool busy){
    CpuGuard guard;
    auto& c=smart_clock;
    if(!options.adaptive_cpu || preferred_cpu_mhz==CPU_AUTO || governor_running)return;
    if(c.pending){restore_smart_clock();return;}
    if(!c.active){
#ifndef TWATCH_SIMULATOR
        if(c.sampler_failed && uint32_t(now-c.sampled)<5000)return;
        if(!cpu_sampler_begin()){
            ++c.failures;c.sampler_failed=true;c.sampled=now;return;
        }
        c.sampler_failed=false;
        for(unsigned i=0;i<2;++i)c.baseline[i]=cpu_sampler_snapshot(i);
#endif
        governor.reset();c.sampled=now;c.active=true;++c.entries;
    }
    const uint32_t elapsed=now-c.sampled;
    if(elapsed<CpuGovernor::window_ms && !(busy && !c.boosted))return;
    c.sampled=now;
    int load[2];
    for(unsigned i=0;i<2;++i){
#ifdef TWATCH_SIMULATOR
        load[i]=sim::hardware.core_load[i];
#else
        const auto next=cpu_sampler_snapshot(i);
        load[i]=cpu_window_load(c.baseline[i],next,elapsed,configTICK_RATE_HZ);
        c.baseline[i]=next;
#endif
    }
    if(busy){
        if(!c.boosted)++c.boosts;
        governor.reset();
        apply_governor_target(getCpuFrequency(),240);
    }else governor_sample(load[0],load[1],elapsed);
    c.boosted=busy;
}
void load_cpu_preference() {
    CpuGuard guard;
    stop_governor();
    smart_clock={};
    uint32_t saved = CPU_DEFAULT_MHZ;
    Preferences prefs;
    if (prefs.begin("watchpower", true)) {
        saved = prefs.getUInt("cpu_mhz", CPU_DEFAULT_MHZ);
        prefs.end();
    }
    preferred_cpu_mhz = valid_cpu_preference(saved) ? saved : CPU_DEFAULT_MHZ;
    if (!restoreCpuFrequency() || (preferred_cpu_mhz == CPU_AUTO && !start_governor())) {
        stop_governor();
        preferred_cpu_mhz = CPU_DEFAULT_MHZ;
        restoreCpuFrequency();
    }
    cpu_initialized = true;
}
void pause_cpu_governor() { CpuGuard guard; restore_smart_clock(); stop_governor(); }
void resume_cpu_governor() {
    CpuGuard guard;
    if (preferred_cpu_mhz == CPU_AUTO) {
        // Wake into a safe high-performance state until a fresh window arrives.
        setCpuFrequency(CPU_DEFAULT_MHZ);
        start_governor();
    }
}
uint32_t last_activity = 0, last_input = 0, screenoff_timeout = POWER_DEFAULT_SCREENOFF_MS;
uint32_t autolock_timeout = POWER_DEFAULT_AUTOLOCK_MS;
ShutdownTarget shutdown_target = ShutdownTarget::Sleep;
bool lock_due(uint32_t now) {
    return autolock_timeout && !pin_lock_active() &&
           uint32_t(now-last_input)>=autolock_timeout;
}
void apply_idle_lock(uint32_t now) {
    if (lock_due(now)) pin_lock_activate();
}
bool consume_click = false;
bool blank_on_release = false;
bool locked = false, off = false, asleep = false, requested = false;
bool light_asleep=false;
bool glance=false, glance_cooldown=false;
bool motion_display_pending=false;
uint32_t motion_display_requests=0,motion_display_restores=0;
uint32_t motion_panel_start=0,motion_panel_ms=0,motion_panel_max_ms=0;
void motion_display_ready(){
    if(!motion_display_pending)return;
    motion_panel_ms=millis()-motion_panel_start;
    if(motion_panel_ms>motion_panel_max_ms)motion_panel_max_ms=motion_panel_ms;
    ++motion_display_restores;motion_display_pending=false;
}
uint32_t glance_at=0;
constexpr uint32_t glance_ms=5000, glance_settle_ms=700;
PowerLifecycle lifecycle;
WakeRegistry background_wakes;
BatteryTrials trials;
uint32_t lora_sleeps=0,lora_wakes=0,lora_errors=0;
bool lora_wake_fault=false;
uint32_t last_idle_attempt=0;
WakePlan next_wake(uint32_t now){
    WakePlan plan;
    plan.consider(WakeReason::NfcExpiry,nfc_reader_expiry_ms(now));
    if(timer_expired() || timer_is_running())
        plan.consider(WakeReason::Timer,timer_panel_state().remaining_ms);
    if(alarm_has_deadline()){
        const auto pending=alarm_snooze_deadline();
        if(alarm_is_ringing())plan.consider(WakeReason::Alarm,0);
        else if(pending)plan.consider(WakeReason::Snooze,snooze_remaining(pending,now));
        else{
            // Cache only. Never initiate an RTC transaction under the sleep guards.
            const auto clock=status_cache_snapshot();
            if(!clock.clock_valid || uint32_t(now-clock.clock_at)>60000)
                plan.consider(WakeReason::ClockCheck,0);
            else{
                struct tm t{};
                clock_screen_get_local_time(&t);
                if(mktime(&t)==time_t(-1))plan.consider(WakeReason::ClockCheck,0);
                else plan_daily_alarm(plan,t.tm_hour,t.tm_min,t.tm_sec,
                        alarm_get_hour(),alarm_get_minute(),alarm_fired_today(t.tm_yday));
            }
        }
    }
    if(autolock_timeout && !pin_lock_active()){
        const uint32_t elapsed=now-last_input;
        plan.consider(WakeReason::Pin,elapsed>=autolock_timeout?0:autolock_timeout-elapsed);
    }
    // Existing PIN and alert deadlines win ties. Only schedule a wake here.
    // api_client_tick rechecks permissions after sleep admission is released.
    if(save_enabled && lifecycle.mode()==PowerMode::Saving)
        background_wakes.plan(plan,now);
    return plan;
}
#ifdef TWATCH_SIMULATOR
WakePlan simulated_plan;
uint32_t simulated_start=0;
#endif
bool final_storage_started=false, final_storage_retried=false;
void sync_input();
#ifndef TWATCH_SIMULATOR
bool panel_transition_pending=false;
bool touch_wake_wait_release=false;
uint32_t panel_last_attempt=0;
void panel_transition(bool force=false) {
    if(!panel_transition_pending || !qspi_display_idle())return;
    const auto now=millis();
    if(!force && uint32_t(now-panel_last_attempt)<100)return;
    panel_last_attempt=now;
    if(off){
        instance.setBrightness(0);
        if(!qspi_display_idle() || !qspi_display_prepare_sleep())return;
        if(!i2c_bus_ready(0x20))return;
        const auto before=i2c_bus_failures();
        instance.sleepDisplay(); // SLPIN is already acknowledged; then gate panel rail
        if(i2c_bus_failures()!=before)return;
    }else{
        if(!i2c_bus_ready(0x20))return;
        const auto before=i2c_bus_failures();
        instance.wakeupDisplay();
        if(i2c_bus_failures()!=before || !qspi_display_panel_awake())return;
        instance.setBrightness(settings_get_brightness());
        if(!qspi_display_idle() || instance.getBrightness()!=settings_get_brightness())return;
        qspi_display_pause(false);
        auto* timer=lv_display_get_refr_timer(lv_display_get_default());
        if(timer)lv_timer_resume(timer);
        lv_obj_invalidate(lv_screen_active());
        motion_display_ready();
    }
    panel_transition_pending=false;
    sync_input();
}
#endif

#ifdef TWATCH_SIMULATOR
PowerHold wake_hold;
uint32_t last_shutdown_ms=0,last_shutdown_blockers=0;
#else
// Only our intentional deep-sleep path sets this cookie. Cold boots remain normal.
RTC_DATA_ATTR uint32_t deep_wake_cookie = 0;
RTC_DATA_ATTR uint32_t last_shutdown_ms=0,last_shutdown_blockers=0;
constexpr uint32_t deep_wake_magic = 0x50575235;
#endif
void sync_input() {
#ifndef TWATCH_SIMULATOR
    for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
        const bool enabled=!locked && !off && !panel_transition_pending;
        if(enabled)lv_indev_wait_release(input);
        lv_indev_enable(input,enabled);
    }
#endif
}
}
bool setCpuFrequency(uint32_t mhz) {
    CpuGuard guard;
    if (!valid_cpu_frequency(mhz)) return false;
#ifdef TWATCH_SIMULATOR
    return sim::hardware.watch.set_cpu_frequency(mhz);
#else
    // The Arduino HAL handles clock configuration and peripheral callbacks.
    // Read the actual frequency back instead of trusting the request.
    return setCpuFrequencyMhz(mhz) && getCpuFrequencyMhz() == mhz;
#endif
}

uint32_t getCpuFrequency() {
    CpuGuard guard;
#ifdef TWATCH_SIMULATOR
    return sim::hardware.watch.cpu_frequency();
#else
    return getCpuFrequencyMhz();
#endif
}
uint32_t getPreferredCpuFrequency() { CpuGuard guard; return preferred_cpu_mhz; }
bool cpuAutomaticEnabled() { CpuGuard guard; return preferred_cpu_mhz == CPU_AUTO; }
int getCpuLoad(unsigned core) { CpuGuard guard; return core < 2 ? cpu_load[core] : -1; }
CpuGovernorStats cpu_governor_stats(){
    CpuGuard guard;
    auto stats=governor.stats();
    stats.temporary=smart_clock.active;
    stats.running=governor_running || stats.temporary;
    stats.restore_pending=smart_clock.pending;
    stats.smart_entries=smart_clock.entries;
    stats.smart_restores=smart_clock.restores;
    stats.smart_failures=smart_clock.failures;
    stats.smart_boosts=smart_clock.boosts;
    return stats;
}

bool increaseCpuFrequency() {
    CpuGuard guard;
    const uint32_t current = getCpuFrequency();
    return setCpuFrequency(current < 80 ? 80 : current < 160 ? 160 : 240);
}
bool decreaseCpuFrequency() {
    CpuGuard guard;
    const uint32_t current = getCpuFrequency();
    return setCpuFrequency(current > 240 ? 240 : current > 160 ? 160 : 80);
}
bool restoreCpuFrequency() {
    CpuGuard guard;
    if (preferred_cpu_mhz == CPU_AUTO) {
        governor.reset();
        return setCpuFrequency(CPU_DEFAULT_MHZ);
    }
    return setCpuFrequency(preferred_cpu_mhz);
}

bool setCpuFrequencyPreference(uint32_t mhz) {
    CpuGuard guard;
    if (!valid_cpu_preference(mhz)) return false;
    const uint32_t previous = getCpuFrequency();
    const uint32_t old_preference = preferred_cpu_mhz;
    if (mhz == CPU_AUTO && old_preference == CPU_AUTO && governor_running) return true;
    if (!setCpuFrequency(mhz == CPU_AUTO ? CPU_DEFAULT_MHZ : mhz)) {
        if (valid_cpu_frequency(previous)) setCpuFrequency(previous);
        return false;
    }
    if (mhz == CPU_AUTO && !start_governor()) {
        if (valid_cpu_frequency(previous)) setCpuFrequency(previous);
        return false;
    }
    if (mhz != old_preference || cpu_boot_deferred) {
        Preferences prefs;
        const bool opened = prefs.begin("watchpower", false);
        const bool saved = opened && prefs.putUInt("cpu_mhz", mhz) == sizeof(uint32_t);
        if (opened) prefs.end();
        if (!saved) {
            if (old_preference != CPU_AUTO) stop_governor();
            if (valid_cpu_frequency(previous)) setCpuFrequency(previous);
            return false;
        }
    }
    smart_clock.active=smart_clock.pending=smart_clock.boosted=false;
    preferred_cpu_mhz = mhz;cpu_boot_deferred=false;
    if (mhz != CPU_AUTO) stop_governor();
    return true;
}

const BatteryTrials& power_trials(){return trials;}
uint32_t power_trial_elapsed(){return trials.elapsed(millis());}
void power_trial_cancel(){trials.cancel();}
void power_sample_battery(){
    bool external=false;
    if(!status_cache_sample_battery(trials.active()?&external:nullptr)){
        trials.flag("Battery read failed");
    }else if(external)trials.flag("External power detected");
}
static uint8_t trial_radios(){
    uint8_t mask=0;
    for(unsigned i=0;i<RADIO_KIND_COUNT;++i)
        if(radio_control_powered(static_cast<RadioKind>(i)))mask|=1u<<i;
    return mask;
}
const char* power_trial_toggle(){
    if(!ui_task_is_owner() || power_shutting_down() || power_is_asleep())return "Watch busy";
    if(trials.active() && trials.issue()){
        trials.cancel();
        return "Run discarded";
    }
    bool external=false;
    if(!status_cache_sample_battery(&external))return "Battery unavailable. Retry";
    if(external || webpanel_is_running() || usb_sd_is_running()){
        trials.flag("External power or Panel");
        return "Unplug USB and stop Panel";
    }
    const auto sample=status_cache_snapshot();
    const auto now=sample.battery_at;
    const auto stats=lifecycle.snapshot(now);
    if(!trials.active()){
        return trials.start(now,sample.battery_percent,save_enabled,options.minutes,stats,trial_radios())
            ? "Started. Leave Diagnostics freely" : "Unable to start";
    }
    if(trials.elapsed(now)<900000u)return "Run for at least 15 min or cancel";
    if(trials.finish(now,sample.battery_percent,stats,trial_radios()))return "Result saved in RAM";
    return trials.issue()?trials.issue():"Unable to finish";
}

PowerOptions power_options(){return options;}
void power_set_options(const PowerOptions& value){
    if(!PowerOptions::valid(value.minutes))return;
    if(value.minutes!=options.minutes || value.polling!=options.polling ||
       value.wifi!=options.wifi || value.bluetooth!=options.bluetooth ||
       value.adaptive_cpu!=options.adaptive_cpu || value.nfc!=options.nfc ||
       value.gps!=options.gps || value.lora_rx!=options.lora_rx)trials.flag("Power settings changed");
    restore_idle();
    options=value;
    if(!options.nfc)radio_control_nfc_idle(false);
    if(!options.gps)gps_manager_smart_idle(false);
}
void power_panel_changed(){
    if(webpanel_is_running())trials.flag("Panel started");
    if(webpanel_is_running()){radio_control_nfc_idle(false);gps_manager_smart_idle(false);}
    if(!webpanel_is_running()){
        restore_idle(RadioPowerReason::Normal);
        return;
    }
    const auto now=millis();
    lifecycle.saving(false,now);
    restore_smart_clock();
    idle_allowed=false;
    wifi_manager_idle_link(false,now);
    radio_power_request(RadioKind::Bluetooth,RadioPowerAction::Restore,RadioPowerReason::Panel);
    panel_performance(now,true);
}
PowerMode power_mode(){return lifecycle.mode();}
bool power_save_enabled(){return save_enabled;}
uint32_t power_idle_wait_ms(uint32_t now){
    // Only an idle Wi-Fi station with no polling fallback gets the longer wait.
    // Preserve the original cap for BLE, motion fallback and changing drivers.
    const bool quiet=idle_station && off && !glance && !motion_requires_polling() &&
        !radio_control_driver_busy() && !radio_control_powered(RadioKind::Bluetooth) &&
        !gps_screen_is_powered() && !nfc_reader_powered() && !meshtastic_is_active() &&
        !pager_is_running() && !scan_radio_running() && !weather_is_fetching() &&
        !timezone_running() && storage_idle() && audio_idle();
    BackgroundWait wait(quiet);
    wait.limit(BackgroundWait::remaining(now,last_idle_attempt,500));
    wait.limit(next_wake(now).ms);
    return wait.ms;
}
bool power_idle_allowed(){return idle_allowed && !radio_power_ble_busy() && !radio_job_busy() && radio_session_active()==RadioSession::None;}
void power_set_save_enabled(bool enabled){
    if(enabled!=save_enabled)trials.flag("Smart Power changed");
    if(!enabled){
        if(glance){
            // A remote settings change is not PIN activity.
            const auto input=last_input;
            power_note_activity(millis());
            last_input=input;
        }
        motion_set_idle(false,millis());
        radio_control_nfc_idle(false);
        gps_manager_smart_idle(false);
        lifecycle.saving(false,millis());
        restore_idle(RadioPowerReason::Disabled);
        lifecycle.observe(0,millis());
        lifecycle.idle_blocked(0);
    }
    save_enabled=enabled;
}
void power_note_activity(uint32_t now) {
    glance_cooldown=false;
    if(glance){
        glance=false;
        lifecycle.screen(false,now);
        gps_manager_resume_foreground();
    }
    motion_set_idle(false,now);
    radio_control_nfc_idle(false);
    nfc_detection_user_activity();
    gps_manager_smart_idle(false);
    restore_idle();
    lifecycle.saving(false,now);
    last_input = last_activity = now;
}
bool power_note_display_activity(uint32_t now, uint32_t inactive_ms) {
    if (off || inactive_ms >= uint32_t(now-last_activity)) return false;
    if(glance){
        // LVGL may still report a touch from before the display went dark.
        if(inactive_ms>=uint32_t(now-glance_at))return false;
        power_note_activity(now-inactive_ms);
        return true;
    }
    last_input = last_activity = now-inactive_ms;
    return true;
}
void power_set_screenoff_timeout(uint32_t ms, uint32_t now) {
    screenoff_timeout = ms;
    power_note_activity(now);
}
uint32_t power_get_screenoff_timeout() { return screenoff_timeout; }
void power_set_autolock_timeout(uint32_t ms, uint32_t now) {
    autolock_timeout = ms;
    power_note_activity(now);
}
uint32_t power_get_autolock_timeout() { return autolock_timeout; }

bool power_screen_locked() { return locked; }
bool power_screen_off() { return off; }
bool power_motion_glance(){return glance;}
bool power_is_asleep(){return asleep || light_asleep;}
PowerLifecycleStats power_lifecycle_stats(){
    const auto now=millis();
    auto s=lifecycle.snapshot(now);
    s.lora_sleeps=lora_sleeps;s.lora_wakes=lora_wakes;s.lora_errors=lora_errors;
    s.motion_display_requests=motion_display_requests;
    s.motion_display_restores=motion_display_restores;
    s.motion_panel_ms=motion_panel_ms;s.motion_panel_max_ms=motion_panel_max_ms;
    s.next=next_wake(now);
    const auto elapsed=uint32_t(now-last_activity);
    s.idle_remaining=!save_enabled || elapsed>=options.delay()?0:options.delay()-elapsed;
    const auto wifi=radio_power_status(RadioKind::Wifi);
    s.wifi_enabled=options.wifi;
    s.wifi_connected=wifi.connected;
    s.wifi_mode=radio_mode_name(wifi.mode);
    s.wifi_requested=wifi.requested;
    s.wifi_actual=wifi.actual;
    s.wifi_last_error=wifi.last_error;
    s.wifi_consumer=wifi.consumer;
    s.wifi_last_demand=wifi.last_demand;
    s.wifi_retry_ms=wifi.retry_ms;
    s.wifi_eligible=options.wifi && s.mode==PowerMode::Saving && wifi.can_reduce &&
        !(s.blockers&(BlockUsb|BlockPanel|BlockJob|BlockAddon));
    s.modem=wifi.state==RadioPowerState::Reduced;
    s.wifi_state=radio_power_state(wifi.state);
    s.wifi_reason=radio_power_reason(wifi.reason);
    s.wifi_last_wake=radio_power_reason(wifi.last_wake);
    s.wifi_reductions=wifi.reductions;
    s.wifi_restores=wifi.restores;
    s.wifi_failures=wifi.failures;
    s.wifi_reconnects=wifi.reconnects;
    s.wifi_reduced_ms=wifi.reduced_ms;
    s.wifi_normal_ms=wifi.normal_ms;
    s.wifi_performance_ms=wifi.performance_ms;
    s.wifi_cooldown_ms=wifi.cooldown_ms;
    s.wifi_fallback_ms=wifi.fallback_ms;
    s.wifi_fallbacks=wifi.fallbacks;
    s.wifi_listen_beacons=WifiPower::listen_beacons;
    s.slow=power_idle_allowed();s.gps_owners=radio_power_status(RadioKind::Gps).owners;
    // Manager leases are the source of truth. Never acquire a radio just to
    // report it. Include simultaneous consumers even when Panel is running.
    auto add=[&](const char* name){
        const auto used=strlen(s.owners);
        snprintf(s.owners+used,sizeof(s.owners)-used,"%s%s",used?", ":"",name);
    };
    if(wifi.panel)add("Panel");
    else if(wifi.session!=RadioSession::None)add("Radio session");
    if(usb_sd_is_running())add("USB SD");
    if(wifi.job!=RadioJob::None)add(radio_job_name(wifi.job));
    if(wifi.powered)add(s.modem?"Wi-Fi (modem sleep)":"Wi-Fi");
    const auto ble=radio_power_status(RadioKind::Bluetooth);
    s.ble_normal_ms=ble.normal_ms;s.ble_performance_ms=ble.performance_ms;s.ble_reduced_ms=ble.reduced_ms;
    s.ble_slow_adverts=mouse_hid_slow_entries();
    s.ble_consumer=ble.consumer;s.ble_state=radio_power_state(ble.state);
    s.ble_operation=ble.actual;s.ble_entries=ble.reductions;s.ble_restores=ble.restores;
    s.ble_failures=ble.failures;s.ble_cooldown_ms=ble.cooldown_ms;
    if(ble.powered)add(ble.consumer);
    const auto nfc=radio_power_status(RadioKind::Nfc);
    s.nfc_state=radio_power_state(nfc.state);s.nfc_consumer=nfc.consumer;
    if(nfc.powered)add(nfc.consumer);
    if(gps_manager_powered()){
        if(!s.gps_owners)add(gps_manager_power_stats().state);
        for(unsigned i=0;i<unsigned(GpsClient::Count);++i)
            if(s.gps_owners&(1u<<i))add(gps_manager_client_name(GpsClient(i)));
    }
    const auto lora=radio_power_status(RadioKind::LoRa);
    if(lora.powered)add(lora.consumer);
    if(!audio_idle())add("Audio");
    if(!storage_idle())add("Storage");
    if(!*s.owners)add("None");
    s.last_shutdown_ms=last_shutdown_ms;s.last_shutdown_blockers=last_shutdown_blockers;return s;
}
bool power_shutting_down() { return hold.armed() || requested || asleep; }

void screenlock() {
    if (locked) return;
    vault::auto_lock();vault_screen_power_hidden();idwallet_screen_power_hidden();
    locked = true;
    assist_cancel_all();
    nfc_emulator_stop();nfc_saved_screen_stop();nfc_screen_clear_result();nfc_write_screen_hidden();
    wifi_discovery_stop();wifi_manager_cancel_connect();
    scan_screen_stop();radio_analyze_screen_stop();wardriver_screen_hidden();analyze_screen_stop();bt_analyze_screen_stop();waterfall_screen_stop();camera_screen_stop();
    sync_input();
#ifdef TWATCH_ADDON_SDK
    addon_sdk_power_hidden(true);
#endif
}

void screenunlock() {
    if (!locked || power_shutting_down()) return;
    locked = false;
    sync_input();
}

bool power_navigation_active(){
    return !pin_lock_active() && !power_shutting_down() &&
           (map_screen_guidance_active() || car_screen_guidance_active());
}

void screenoff() {
    if (off) return;
    vault::auto_lock();vault_screen_power_hidden();idwallet_screen_power_hidden();
    assist_cancel_all();
    nfc_emulator_stop();nfc_saved_screen_stop();nfc_screen_clear_result();nfc_write_screen_hidden();
    wifi_discovery_stop();wifi_manager_cancel_connect();
    scan_screen_stop();radio_analyze_screen_stop();wardriver_screen_hidden();analyze_screen_stop();bt_analyze_screen_stop();waterfall_screen_stop();camera_screen_stop();
    if(power_shutting_down())gps_track_stop();
    if(adsb_screen_is_active())adsb_screen_stop();
    // A deliberate screen blank may leave guidance running. Explicit lock,
    // exit, radio Off and shutdown retain their normal release paths.
    if(!glance && !power_navigation_active())
        gps_manager_pause_foreground();
    glance=false;
    motion_display_pending=false;
    off = true;
#ifndef TWATCH_SIMULATOR
    touch_wake_wait_release=false;
    for(auto* input=lv_indev_get_next(nullptr);input;input=lv_indev_get_next(input))
        if(lv_indev_get_type(input)==LV_INDEV_TYPE_POINTER &&
           lv_indev_get_state(input)==LV_INDEV_STATE_PRESSED)touch_wake_wait_release=true;
#endif
#ifdef TWATCH_ADDON_SDK
    addon_sdk_power_hidden(false);
#endif
    lifecycle.screen(true,millis());
    sync_input();
    pin_lock_on_screenoff();
#ifdef TWATCH_SIMULATOR
    sim::hardware.watch.set_display_on(false);
#else
    // Pause first: no new transfers can start while transitioning the panel.
    qspi_display_pause(true);
    auto* timer = lv_display_get_refr_timer(lv_display_get_default());
    if (timer) lv_timer_pause(timer);
    panel_transition_pending=true;
    qspi_display_drain(); // at most one bounded wait; retry later if quarantined
    panel_transition(true);
#endif
}

static void resume_display(bool motion,uint32_t now) {
    if (!off || power_shutting_down()) return;
    motion_display_pending=motion;
    if(motion){motion_panel_start=millis();++motion_display_requests;}
    // An ordinary display timeout before Smart Power's idle deadline is
    // still Awake. Restore the current tool in place; reserve the clock
    // glance for actual Smart Power idle or the protected lock screen.
    glance=motion && save_enabled && (pin_lock_active() || lifecycle.mode()==PowerMode::Saving ||
        IdleSleepPolicy::due(now,last_activity,save_enabled,options.delay()));
    if(glance)glance_at=now;
    // Only a glance or locked motion switches to the protected clock.
    if(motion&&(glance||pin_lock_active())){
        if(pin_lock_active())pin_lock_on_screenoff();
        else clock_screen_show();
    }
    off = false;
    if(!motion)pin_lock_show_unlock();
    if(!glance)gps_manager_resume_foreground();
    lifecycle.screen(false,now,glance);
#ifndef TWATCH_SIMULATOR
    panel_transition_pending=true;
#endif
    sync_input();
#ifdef TWATCH_SIMULATOR
    sim::hardware.watch.set_display_on(true);
    motion_display_ready();
#else
    qspi_display_drain();
    panel_transition(true);
#endif
#ifdef TWATCH_SIMULATOR
    instance.setBrightness(settings_get_brightness());
#endif
    if(!glance){
        const auto input=last_input;
        power_note_activity(now);
        // Motion lights the display but is not a deliberate PIN interaction.
        if(motion)last_input=input;
    }
}

void screenon(){
    if(glance)power_note_activity(millis());
    else resume_display(false,millis());
}
void power_alert_wake(){
    if(power_shutting_down() || power_is_asleep())return;
    apply_idle_lock(millis());
    const auto input=last_input;
    screenon();
    last_activity=millis();
    last_input=input;
#ifndef TWATCH_SIMULATOR
    clock_motion_brighten();
#endif
}

bool power_register_wake(WakeRegistry::Provider provider){return background_wakes.attach(provider);}
void power_unregister_wake(WakeRegistry::Provider provider){background_wakes.detach(provider);}
void power_init() {
    auto stage=[](StartupStage s,const char* name){
        if(startup_trace_active()){startup_trace_detail(s,millis());crash_stage(CrashLane::UI,name);}
    };
    stage(StartupStage::PowerUsbPolicy,"Power: USB admission");
    power_usb_connection_changed(false);
    power_register_wake(api_client_wakes);
    stage(StartupStage::PowerRadioPolicy,"Power: radio policy");
    radio_power_init();
    // Resuming light sleep must not overwrite a temporary runtime override.
    if (!cpu_initialized) {
#ifndef TWATCH_SIMULATOR
        cpu_mutex = xSemaphoreCreateRecursiveMutexStatic(&cpu_mutex_storage);
#endif
        stage(StartupStage::PowerCpuPolicy,"Power: CPU preference");
        if(recovery_safe_mode()||boot_recovery_active()){
            // Keep the already established boot clock; do not re-enter the
            // CPU clock driver or start a governor after a crash. The saved
            // preference remains intact for a subsequent normal boot.
            const auto current=getCpuFrequency();
            preferred_cpu_mhz=valid_cpu_frequency(current)?current:CPU_DEFAULT_MHZ;
            cpu_boot_deferred=true;cpu_initialized=true;
        }else load_cpu_preference();
    }
    stage(StartupStage::PowerActivity,"Power: activity initialization");
    power_note_activity(millis());
#ifndef TWATCH_SIMULATOR
    // AXP2101 generates independent falling/press and rising/release IRQs.
    // Keep a longer hardware emergency cutoff; the normal 3-second action
    // is software deep sleep, not the PMIC cutting all power rails.
    stage(StartupStage::PowerPmuOffTime,"Power: PMU cutoff");
    instance.pmu.setPowerKeyPressOffTime(XPOWERS_POWEROFF_10S);
    stage(StartupStage::PowerPmuIrq,"Power: PMU key interrupts");
    instance.pmu.enableIRQ(XPOWERS_AXP2101_PKEY_NEGATIVE_IRQ | XPOWERS_AXP2101_PKEY_POSITIVE_IRQ);
#endif
}

namespace {
bool lora_sleep_allowed(){
    return options.lora_rx && save_enabled && off && !glance && !lora_wake_fault &&
           lifecycle.mode()==PowerMode::Saving && radio_mode_allows(RadioKind::LoRa) &&
           !radio_control_pending(RadioKind::LoRa) && !pager_is_running() && !subghz_active() &&
           meshtastic_sleep_ready();
}
// A mailbox publication can outlive its radio claim. Service it on the UI
// task before suspending. Deferred NFC expiry uses the hardware wake plan.
bool pending_ui_work(){
    return event_service_pending() || timezone_running() || weather_is_fetching() ||
           nfc_write_screen_worker_ready() || nfc_memory_screen_worker_ready();
}
UsbSleepGuard usb_sleep_guard;
bool usb_data_host_present(){
#ifdef TWATCH_SIMULATOR
    return sim::hardware.watch.usb_host_connected();
#else
    // A configured or enumerating TinyUSB host must stay serviced, even if
    // no SD medium is exposed. CDC serial/flashing connections are protected.
    return tud_connected() || tud_mounted();
#endif
}
void observe_usb_power(uint32_t& blocked,bool external){
    if(external)trials.flag("External power detected");
    if(usb_sleep_guard.observe(external,usb_data_host_present(),millis()))blocked|=BlockUsbHost;
}
uint32_t idle_blockers(uint32_t* drivers=nullptr){
    if(drivers)*drivers=0;
    uint32_t blocked=0;
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_sleep_blocked())blocked|=BlockAddon;
#endif
    if(radio_control_driver_busy()||api_client_running()||radio_job_busy() || scan_radio_running())blocked|=BlockRadio|BlockJob;
    // A scheduled request can become due between maintenance passes.
    // Check before suspending radio admission, never start it under guards.
    if(pending_ui_work() || api_client_schedule_due())blocked|=BlockJob;
    if(!audio_idle())blocked|=BlockAudio;
    // A GSI2 build still owns its checkpoint pipeline between SD batches.
    // Keep the CPU/storage available even if the queue is momentarily empty.
    if(!storage_idle() || storage_needs_remount() || maps::search_build_running())blocked|=BlockStorage;
    if(usb_sd_is_running() || usb_sd_preparing() || usb_sd_stop_pending())blocked|=BlockUsb;
    if(webpanel_is_running() || radio_session_active()==RadioSession::Panel)blocked|=BlockPanel;
    if(webpanel_is_running() || radio_session_active()!=RadioSession::None)blocked|=BlockRadio;
    if(gps_screen_is_powered() || nfc_reader_powered())blocked|=BlockPeripheral;
    // A failed rail read must not make an active receiver appear absent.
    const bool rail=sx1262_powered();
    if(rail && drivers)*drivers|=16u;
    if((rail||meshtastic_is_active()) && (!rail||!lora_sleep_allowed()))blocked|=BlockPeripheral;
    // Stopwatch elapsed time uses millis(), which advances through light sleep.
    if(next_wake(millis()).blocked())blocked|=BlockDeadline;
    if(motion_requires_polling())blocked|=BlockMotion;
#ifdef TWATCH_SIMULATOR
    if(radio_control_powered(RadioKind::Bluetooth) ||
       WiFi.getMode()!=WIFI_OFF)blocked|=BlockRadio;
    if(instance.pmu.isEnableDLDO1())blocked|=BlockPeripheral;
    observe_usb_power(blocked,sim::hardware.watch.usb_power_present());
#endif
    const auto spi=spi_bus_stats();
    if(spi.active || spi.waiters || spi.lifecycle)blocked|=BlockSpi;
#ifndef TWATCH_SIMULATOR
    wifi_mode_t mode;
    if(radio_control_driver_busy())blocked|=BlockRadio;
    else if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE){
        blocked|=BlockRadio;
        if(drivers)*drivers|=32u;
    }else if(esp_wifi_get_mode(&mode)!=ESP_ERR_WIFI_NOT_INIT){
        // Even WIFI_OFF can leave the driver initialized.
        blocked|=BlockRadio;
        if(drivers)*drivers|=64u;
    }
    if(wardriver_is_running() || wardriver_storage_pending() ||
       pager_is_running() || subghz_active() ||
       mifare_dict_running() || onboarding_needed())blocked|=BlockPeripheral;
    if(panel_transition_pending || !qspi_display_idle())blocked|=BlockDisplay;
    const auto wire=i2c_bus_stats();
    if(wire.active || wire.cooling || !i2c_bus_ready(0x34))blocked|=BlockI2c;
    else{
        const auto before=i2c_bus_failures();
        // Keep battery-trial invalidation independent of CPU sleep admission.
        // Charging and charge-complete IRQs already wake through PMU_INT.
        observe_usb_power(blocked,instance.pmu.isVbusIn());
        if(instance.pmu.isEnableDLDO1())blocked|=BlockPeripheral;
        if(i2c_bus_failures()!=before)blocked|=BlockI2c;
    }
    if(digitalRead(PMU_INT)==LOW || digitalRead(0)==LOW)blocked|=BlockIrq;
#endif
    return blocked;
}
void resume_admission(){
    storage_resume();radio_manager_suspend(false);audio_suspend(false);
}
// Only after all shutdown blockers have cleared: darken the panel without
// requiring the normal sleepDisplay() I2C rail-gating handshake. A display
// command failure must never prevent ROM download entry.
void blank_bootloader_display(){
    instance.setBrightness(0);
#ifdef TWATCH_SIMULATOR
    sim::hardware.watch.set_display_on(false);
#else
    qspi_display_prepare_sleep(); // bounded, best-effort QSPI SLPIN
#endif
    off=true;
}
#ifndef TWATCH_SIMULATOR
// Only borrowed during light sleep. EXT0 stays with the motion sensor and
// active-low EXT1 stays with the buttons and touch controller.
struct MeshWakePin {
    const gpio_num_t pin=static_cast<gpio_num_t>(LORA_IRQ);
    bool masked=false;
    bool arm(){
        if(gpio_intr_disable(pin)!=ESP_OK)return false;
        masked=true;
        return gpio_wakeup_enable(pin,GPIO_INTR_HIGH_LEVEL)==ESP_OK &&
               esp_sleep_enable_gpio_wakeup()==ESP_OK;
    }
    void restore(){
        if(!masked)return;
        masked=false;
        // Do not re-enable the ISR as a level trigger on a latched DIO1.
        const bool disabled=gpio_wakeup_disable(pin)==ESP_OK;
        const bool edge=gpio_set_intr_type(pin,GPIO_INTR_POSEDGE)==ESP_OK;
        const bool enabled=edge && gpio_intr_enable(pin)==ESP_OK;
        if(!disabled || !enabled){++lora_errors;lora_wake_fault=true;}
        meshtastic_rx_woke();
    }
    ~MeshWakePin(){restore();}
};
constexpr uint64_t back_wake_mask = 1ULL << GPIO_NUM_0;
constexpr uint64_t button_wake_mask = (1ULL << PMU_INT) | back_wake_mask;
bool arm_power_wakeup(bool touch=false){
    if(esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL)!=ESP_OK)return false;
    // GPIO0 is the active-low Back/BOOT button and is RTC-capable on S3.
    if(rtc_gpio_pullup_en(GPIO_NUM_0)!=ESP_OK || rtc_gpio_pulldown_dis(GPIO_NUM_0)!=ESP_OK)return false;
    if(touch && (rtc_gpio_pullup_en(static_cast<gpio_num_t>(TP_INT))!=ESP_OK ||
                 rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(TP_INT))!=ESP_OK))return false;
    if(esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH,ESP_PD_OPTION_ON)!=ESP_OK)return false;
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5,0,0)
    return esp_sleep_enable_ext1_wakeup_io(button_wake_mask | (touch ? 1ULL << TP_INT : 0),ESP_EXT1_WAKEUP_ANY_LOW)==ESP_OK;
#else
    return esp_sleep_enable_ext1_wakeup(button_wake_mask | (touch ? 1ULL << TP_INT : 0),ESP_EXT1_WAKEUP_ANY_LOW)==ESP_OK;
#endif
}
// This is registered before the application's USB/device services. ESP-IDF
// runs shutdown handlers in reverse registration order, so the dedicated ROM
// request is reasserted at the end of the normal reset sequence.
bool rom_download_armed=false;
void IRAM_ATTR rom_download_shutdown(){
    if(rom_download_armed)REG_WRITE(RTC_CNTL_OPTION1_REG,RTC_CNTL_FORCE_DOWNLOAD_BOOT);
}

// Switch the board's TinyUSB OTG device to the ESP32-S3 internal serial/JTAG
// PHY, following Arduino 2.0.17's usb_switch_to_cdc_jtag sequence. Unlike the
// original implementation, do not allocate an interrupt or semaphore when
// internal RAM may be low. Poll the raw BUS_RESET bit with a bounded wait.
[[noreturn]] void restart_in_rom_bootloader(){
    tud_disconnect();
    delay(150);
    periph_module_reset(PERIPH_USB_MODULE);
    periph_module_disable(PERIPH_USB_MODULE);
    CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
        RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
    CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG,
        USB_SERIAL_JTAG_PHY_SEL | USB_SERIAL_JTAG_USB_PAD_ENABLE | USB_SERIAL_JTAG_PAD_PULL_OVERRIDE);

    // USB D- / D+ are GPIO19 / GPIO20 on ESP32-S3. Hold both lines low
    // briefly to create an actual disconnect instead of just changing PID.
    pinMode(19,OUTPUT_OPEN_DRAIN);pinMode(20,OUTPUT_OPEN_DRAIN);
    digitalWrite(19,LOW);digitalWrite(20,LOW);
    delay(150);
    pinMode(19,INPUT);pinMode(20,INPUT);

    // Switch PHY to hardware serial/JTAG, with D+ pullup and the internal
    // pads reconnected. Use registers because IDF 4.4's C USB HAL header
    // cannot compile as C++.
    SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG,USB_SERIAL_JTAG_DP_PULLUP);
    SET_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,RTC_CNTL_SW_HW_USB_PHY_SEL);
    REG_WRITE(USB_SERIAL_JTAG_INT_ENA_REG,0);
    REG_WRITE(USB_SERIAL_JTAG_INT_CLR_REG,USB_SERIAL_JTAG_USB_BUS_RESET_INT_CLR);
    // Direct flag is also the fallback if all SDK shutdown-handler slots
    // were already occupied when power_boot_gate ran.
    chip_usb_set_persist_flags(0);
    rom_download_armed=true;
    REG_WRITE(RTC_CNTL_OPTION1_REG,RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG,USB_SERIAL_JTAG_USB_PAD_ENABLE);
    const uint32_t started=millis();
    while(!(REG_READ(USB_SERIAL_JTAG_INT_RAW_REG)&USB_SERIAL_JTAG_USB_BUS_RESET_INT_RAW) &&
          uint32_t(millis()-started)<1000)delay(10);
    // No cable/host is also valid: ROM must still boot into download mode.
    chip_usb_set_persist_flags(0);
    REG_WRITE(RTC_CNTL_OPTION1_REG,RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

bool controllers_down(){
    // Stop only after managed leases have drained. Check actual SDK state,
    // not the cached radio toggle. Accepted stop/deinit must finish first.
    WiFi.mode(WIFI_OFF);
    wifi_mode_t mode;
    if(esp_wifi_get_mode(&mode)==ESP_OK){
        esp_wifi_stop();
        if(esp_wifi_deinit()!=ESP_OK)return false;
    }
    if(esp_wifi_get_mode(&mode)==ESP_OK)return false;
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_ENABLED && esp_bluedroid_disable()!=ESP_OK)return false;
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_INITIALIZED && esp_bluedroid_deinit()!=ESP_OK)return false;
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED && esp_bt_controller_disable()!=ESP_OK)return false;
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_INITED && esp_bt_controller_deinit()!=ESP_OK)return false;
    return esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE &&
        esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_UNINITIALIZED;
}
#endif
}
void power_usb_connection_changed(bool attached){
    // A physical reconnect may occur between the periodic PMU samples.
    // Restart only USB admission, not the user inactivity or PIN deadlines.
    usb_sleep_guard=UsbSleepGuard{};
    if(attached)trials.flag("External power detected");
}
void lightsleep(){
    if(glance)return;
    if(!restore_idle() || cpu_governor_stats().restore_pending){lifecycle.idle_blocked(BlockDriver);return;}
    if(power_shutting_down() || light_asleep)return;
    // Retentive sleep: never call the vendor lightSleep(), which unmounts
    // SD and re-enables GPS/NFC unconditionally after wake.
    auto blocked=idle_blockers();
    // Release cached images before testing the storage lease, not a live
    // file or USB host. Screen-off remains usable if any service is active.
    if(blocked&BlockStorage){
        storage_release_image_cache();
        blocked=idle_blockers();
    }
    if(blocked){lifecycle.idle_blocked(blocked);return;}
    screenoff();
#ifndef TWATCH_SIMULATOR
    if(panel_transition_pending){lifecycle.idle_blocked(BlockDisplay);return;}
#endif
    radio_manager_suspend(true);audio_suspend(true);storage_suspend();
    blocked=idle_blockers();
    if(blocked){resume_admission();lifecycle.idle_blocked(blocked);return;}
    const bool mesh_rx=meshtastic_is_active();
    if(clock_screen_motion_wake_enabled() && !motion_prepare_sleep()){
        resume_admission();lifecycle.idle_blocked(BlockMotion);return;
    }
#ifndef TWATCH_SIMULATOR
    // Roll back a manual sleep on every failure, preserving Smart Power IRQs.
    struct MotionGuard {
        bool active=false;
        bool finish(bool sensor_woke){
            if(!active)return false;
            active=false;
            return motion_finish_sleep(sensor_woke);
        }
        ~MotionGuard(){if(active)motion_cancel_sleep();}
    } motion;
    motion.active=motion_interrupt_armed();
    RadioTransition radio_guard;
    if(!radio_guard){resume_admission();lifecycle.idle_blocked(BlockRadio);return;}
    if(!spi_bus_lifecycle_begin()){resume_admission();lifecycle.idle_blocked(BlockSpi);return;}
    // Touch is optional. A missing controller, held finger or stuck-low
    // line must neither veto sleep nor cause a repeated EXT1 wake.
    bool touch_armed=instance.hasTouch() && !touch_wake_wait_release;
    if(touch_armed && digitalRead(TP_INT)==LOW){lifecycle.touch_low();touch_armed=false;}
    bool wake_ready=arm_power_wakeup(touch_armed);
    if(!wake_ready && touch_armed){
        touch_armed=false;
        wake_ready=arm_power_wakeup(false);
    }
    if(!wake_ready){
        spi_bus_lifecycle_end();resume_admission();lifecycle.idle_blocked(BlockDriver);return;
    }
    // The sensor IRQ is active high. Keep the active-low button/touch EXT1
    // mask unchanged. EXT0 is used only here, never by the deep-sleep path.
    if(motion.active && esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(SENSOR_INT),1)!=ESP_OK){
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        spi_bus_lifecycle_end();resume_admission();lifecycle.idle_blocked(BlockMotion);return;
    }
    const auto plan=next_wake(millis());
    if(plan.reason!=WakeReason::None){
        if(plan.blocked() || esp_sleep_enable_timer_wakeup(uint64_t(plan.ms)*1000)!=ESP_OK){
            esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
            spi_bus_lifecycle_end();resume_admission();
            lifecycle.idle_blocked(plan.blocked()?BlockDeadline:BlockDriver);return;
        }
    }
    MeshWakePin mesh_pin;
    if(mesh_rx){
        const bool armed=mesh_pin.arm();
        // Check again with the rising edge masked. A later packet will hold
        // DIO1 high and reject sleep or wake the CPU immediately.
        if(!armed || !lora_sleep_allowed()){
            if(!armed){++lora_errors;lora_wake_fault=true;}
            mesh_pin.restore();
            esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
            spi_bus_lifecycle_end();resume_admission();
            lifecycle.idle_blocked(armed?BlockIrq:BlockDriver);return;
        }
    }
#endif
    // Recheck after arming the pins. A host may have enumerated since the
    // earlier PMU sample. Never consume a pending UI/USB event here.
    const bool usb_busy=usb_sd_is_running()||usb_sd_preparing()||usb_sd_stop_pending();
    const bool usb_host=usb_sleep_guard.host_blocks(usb_data_host_present());
    if(pending_ui_work()||usb_busy||usb_host){
#ifndef TWATCH_SIMULATOR
        if(mesh_rx)mesh_pin.restore();
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        spi_bus_lifecycle_end();
#else
        if(clock_screen_motion_wake_enabled())motion_cancel_sleep();
#endif
        resume_admission();lifecycle.idle_blocked(usb_busy?BlockUsb:usb_host?BlockUsbHost:BlockJob);return;
    }
    diagnostics_pause();pause_cpu_governor();wardriver_screen_stop();screenlock();
    radio_power_ble_pause_accounting();
    lifecycle.light_enter(millis());light_asleep=true;
#ifdef TWATCH_SIMULATOR
    if(mesh_rx)++lora_sleeps;
    simulated_start=millis();
    simulated_plan=next_wake(simulated_start);
#else
    const auto result=esp_light_sleep_start();
    if(result!=ESP_OK)lifecycle.sleep_error(int(result));
    if(motion.active)rtc_gpio_deinit(static_cast<gpio_num_t>(SENSOR_INT));
    const auto cause=esp_sleep_get_wakeup_cause();
    mesh_pin.restore();
    const bool packet=mesh_rx && meshtastic_rx_pending();
    if(mesh_rx && result!=ESP_OK && !packet && result!=ESP_ERR_SLEEP_REJECT){
        ++lora_errors;lora_wake_fault=true;
    }
    if(mesh_rx && result==ESP_OK){
        ++lora_sleeps;
        if(packet)++lora_wakes;
        else if(cause==ESP_SLEEP_WAKEUP_GPIO){++lora_errors;lora_wake_fault=true;}
    }
    const auto wake_pins=result==ESP_OK && cause==ESP_SLEEP_WAKEUP_EXT1
        ? esp_sleep_get_ext1_wakeup_status():0ULL;
    const bool back_woke=wake_pins & back_wake_mask;
    const bool touch_woke=touch_armed && (wake_pins & (1ULL << TP_INT));
    if(touch_armed){
        rtc_gpio_hold_dis(static_cast<gpio_num_t>(TP_INT));
        // Restore the digital pad without replacing the touch driver's ISR.
        rtc_gpio_deinit(static_cast<gpio_num_t>(TP_INT));
    }
    rtc_gpio_hold_dis(GPIO_NUM_0);
    rtc_gpio_deinit(GPIO_NUM_0);
    pinMode(0,INPUT_PULLUP);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    spi_bus_lifecycle_end();
    const bool moved=motion.finish(result==ESP_OK && cause==ESP_SLEEP_WAKEUP_EXT0);
    light_asleep=false;
    const auto reason=back_woke?WakeReason::Back:touch_woke?WakeReason::Touch:
        moved?WakeReason::Motion:packet?WakeReason::LoRa:cause==ESP_SLEEP_WAKEUP_TIMER?plan.reason:
        (wake_pins & (1ULL<<PMU_INT))?WakeReason::Power:WakeReason::Other;
    lifecycle.light_exit(millis(),result==ESP_OK,reason,reason==plan.reason?plan.grouped:0);
    resume_admission();resume_cpu_governor();screenunlock();diagnostics_resume();
    apply_idle_lock(millis());
    if(back_woke){
        event_take_back(); // consume the wake edge, never navigate on it
        screenon();
    }else if(touch_woke)screenon();
    else if(moved)power_motion_wake(millis());
    // Service both on the UI task after restoring admission, including ties.
    // A clock refresh or PIN timeout alone must never illuminate the display.
    if(result==ESP_OK){
        if(alarm_has_deadline()){status_cache_poll_clock();alarm_tick();}
        timer_service_deadline();
    }
    // The latched PMU IRQ is serviced by instance.loop() on the next tick.
    // Charging IRQs and unrelated sensor events leave the display blank.
    // No rail or bus was torn down, so no peripheral is spuriously restarted.
#endif
}
#ifdef TWATCH_SIMULATOR
namespace { void sim_wake(uint32_t now,WakeReason reason=WakeReason::Power); }
#endif
void power_request_shutdown(ShutdownTarget target){
    if(power_shutting_down() || power_is_asleep())return;
    shutdown_target=target;
    requested=true;
}
void poweroff(){deepsleep();}
void deepsleep(){
    // Driver teardown discards the temporary setting. A failed Wi-Fi
    // restore must not block manual shutdown.
    idle_allowed=false;
    wifi_manager_cancel_idle_retry();
    if(asleep||radio_control_driver_busy())return;
    const auto now=millis();
    if(lifecycle.stage()<PowerStage::Stopping){
        lifecycle.begin_shutdown(now);requested=true;
        ble_link_reset();
        webpanel_stop();api_client_stop();
        maps::search_build_pause();maps::stop_scope_index();storage_cancel_usb_handover();
        diagnostics_pause();pause_cpu_governor();wardriver_screen_stop();screenlock();
        if(shutdown_target==ShutdownTarget::Bootloader){
#ifndef TWATCH_SIMULATOR
            // Show Waiting before pausing the renderer; the panel stays
            // available for a Blocked message until shutdown is committed.
            lv_refr_now(nullptr);
            // Do not gate the AMOLED rail or make its sleep command a
            // shutdown prerequisite. Blank it only at the ROM handoff.
            qspi_display_pause(true);
            auto* timer=lv_display_get_refr_timer(lv_display_get_default());
            if(timer)lv_timer_pause(timer);
            qspi_display_drain();
#endif
        }else screenoff();
        assist_cancel_all();
        scan_screen_stop();
        radio_manager_suspend(true);audio_suspend(true);
        gps_track_stop();
        gps_manager_force_off(); // release session/rail without changing the saved mode
        mouse_hid_stop();
        bpa_stop();drone_screen_stop();gatt_explorer_screen_stop();ble_spoof_screen_stop();rid_spoof_screen_stop();
        subghz_radio_screen_stop();lora_radio_screen_stop();band_scanner_screen_stop();
        meshtastic_set_active(false);pager_stop();
        nfc_write_screen_stop();
        nfc_reader_set_powered(false);
#ifndef TWATCH_SIMULATOR
        adsb_stop();wake_word_stop();mic_rec_stop();alarm_stop_chime_loop();
        mifare_dict_request_stop();usb_sd_stop();
#endif
    }
    if(shutdown_target==ShutdownTarget::Bootloader &&
       lifecycle.shutdown_duration(now)>=POWER_BOOTLOADER_DRAIN_TIMEOUT_MS){
        // Never force a reset while there may be a live SD write. Restore
        // admission/UI and retain the blocker mask for Diagnostics.
        last_shutdown_ms=lifecycle.shutdown_duration(now);
        last_shutdown_blockers=lifecycle.shutdown_blocks();
        final_storage_started=final_storage_retried=false;
        lifecycle.cancel_shutdown();requested=false;asleep=false;hold.reset();
        shutdown_target=ShutdownTarget::Sleep;
        resume_admission();resume_cpu_governor();diagnostics_resume();
        screenunlock();
        if(off)screenon();
#ifndef TWATCH_SIMULATOR
        else {
            qspi_display_pause(false);
            auto* timer=lv_display_get_refr_timer(lv_display_get_default());
            if(timer)lv_timer_resume(timer);
        }
#endif
        settings_bootloader_status("Blocked");
        lv_obj_invalidate(lv_screen_active());power_note_activity(now);
        return;
    }
    // Normal UI servicing is suspended during shutdown. Keep teardown alive.
    if(webpanel_is_running())webpanel_tick();
#ifndef TWATCH_SIMULATOR
    usb_sd_service();
#endif
    // At most four cheap stage transitions per call; no waiting loops.
    for(unsigned n=0;n<4;++n){
        const auto stage=lifecycle.stage();
        uint32_t blocked=0;
        if(stage==PowerStage::Stopping){
#ifdef TWATCH_ADDON_SDK
            if(!addon_sdk_shutdown_poll())blocked|=BlockAddon;
#endif
            mouse_hid_tick();
            wifi_discovery_stop();wifi_manager_cancel_connect();
            if(esp_now_link_is_active())esp_now_link_set_active(false);
            if(scan_radio_running())scan_radio_stop();
            if(radio_control_driver_busy()||api_client_running()||radio_job_busy() || mouse_hid_is_running() || scan_radio_running() || esp_now_link_is_active())blocked|=BlockRadio;
            if(!audio_idle())blocked|=BlockAudio;
#ifndef TWATCH_SIMULATOR
            alarm_service_audio();
            const auto bus=spi_bus_stats();
            if(mifare_dict_running() || bus.active || bus.waiters)blocked|=BlockPeripheral;
            else nfc_reader_stop_all();
#endif
        }else if(stage==PowerStage::FinalStorage){
#ifndef TWATCH_SIMULATOR
            if(!final_storage_started){wardriver_stop();final_storage_started=true;}
            // Preserve one final submission retry once already accepted jobs
            // finish. A failed allocation/media is not retried indefinitely.
            if(wardriver_storage_pending() && !final_storage_retried && storage_stats().worker && storage_stats().media){
                auto s=storage_stats();
                if(s.pending || s.active)blocked|=BlockStorage;
                else{wardriver_bg_tick();final_storage_retried=true;}
            }
#endif
            // A track stop may need several ordered batch/finalize jobs.
            track_logger_tick();
            if(track_logger_running()||webpanel_is_running()||storage_stats().upload_reserved)blocked|=BlockStorage;
            if(!blocked){storage_release_image_cache();storage_suspend();}
        }else if(stage==PowerStage::Draining){
            if(!storage_idle())blocked|=BlockStorage;
#ifndef TWATCH_SIMULATOR
            // Keep FAT mounted until every shutdown blocker has cleared.
            if(panel_transition_pending || !qspi_display_idle())blocked|=BlockDisplay;
            const auto spi=spi_bus_stats();
            if(spi.active || spi.waiters || spi.lifecycle)blocked|=BlockSpi;
            const auto wire=i2c_bus_stats();
            if(wire.active || wire.cooling)blocked|=BlockI2c;
#endif
        }else if(stage==PowerStage::Drivers){
#ifdef TWATCH_SIMULATOR
            WiFi.mode(WIFI_OFF);
            lifecycle.advance(0,millis());asleep=true;
            last_shutdown_ms=lifecycle.shutdown_duration(millis());
            last_shutdown_blockers=lifecycle.shutdown_blocks();
            sim::leave_screen();
            if(shutdown_target==ShutdownTarget::Bootloader){
                blank_bootloader_display();usb_persist_restart(RESTART_BOOTLOADER);
            }
            if(shutdown_target!=ShutdownTarget::Sleep)sim_wake(millis());
            return;
#else
            RadioTransition radio_guard;
            if(!radio_guard){lifecycle.advance(BlockRadio,millis());return;}
            if(!controllers_down()){lifecycle.advance(BlockDriver,millis());return;}
            if(sx1262_powered())sx1262_power_boot_off();
            if(sx1262_powered()){lifecycle.advance(BlockDriver,millis());return;}
            if(!spi_bus_lifecycle_begin()){lifecycle.advance(BlockSpi,millis());return;}
            // Recheck ownership after reserving SPI. I2C remains UI-owned;
            // no HAL barrier is held across Wire calls (lock-order inversion).
            uint32_t late=0;
            if(!storage_idle())late|=BlockStorage;
            if(i2c_bus_stats().active)late|=BlockI2c;
            if(!qspi_display_idle() || panel_transition_pending)late|=BlockDisplay;
            if(late){spi_bus_lifecycle_end();lifecycle.advance(late,millis());return;}
            if(shutdown_target==ShutdownTarget::Sleep && !arm_power_wakeup()){
                spi_bus_lifecycle_end();lifecycle.advance(BlockDriver,millis());return;
            }
            // Commit point: no more recoverable blockers after this point.
            // Release SPI lifecycle exclusion before FAT unmount (which uses SPI).
            spi_bus_lifecycle_end();
            if(storage_stats().media){
                instance.uninstallSD();storage_media_removed();
            }
            lifecycle.advance(0,millis());asleep=true;
            last_shutdown_ms=lifecycle.shutdown_duration(millis());
            last_shutdown_blockers=lifecycle.shutdown_blocks();
            if(shutdown_target==ShutdownTarget::Bootloader){
                blank_bootloader_display();
                deep_wake_cookie=0;restart_in_rom_bootloader();
            }
            if(shutdown_target==ShutdownTarget::Restart){
                deep_wake_cookie=0;ESP.restart();return;
            }
            deep_wake_cookie=deep_wake_magic;
            i2c_bus_runtime(false);
            instance.sleep(WakeupSource_t(WAKEUP_SRC_POWER_KEY | WAKEUP_SRC_BOOT_BUTTON),false);
            // SDK should never return; recover via a clean reboot if it does.
            ESP.restart();return;
#endif
        }else return;
        if(!lifecycle.advance(blocked,millis()))return;
    }
}

#ifdef TWATCH_SIMULATOR
namespace {
void sim_wake(uint32_t now,WakeReason reason) {
    const bool motion=reason==WakeReason::Motion;
    const bool cold_boot = asleep;
    if(!cold_boot)apply_idle_lock(now);
    shutdown_target=ShutdownTarget::Sleep;
    if(cold_boot){trials=BatteryTrials{};lifecycle.reboot();final_storage_started=final_storage_retried=false;}
    else {
        if(motion && !motion_sim_pending())motion_sim_event();
        motion_finish_sleep(motion);
        lifecycle.light_exit(now,true,reason);
    }
    resume_admission();
    hold.reset(); wake_hold.reset(); requested = asleep = light_asleep = false;
    resume_display(motion,now);
    screenunlock();
    consume_click = true;
    if (cold_boot) {
        diagnostics_reset();
        governor.clear();
        vault::init();tool_policy_load();layout_load();layout_remote_load();tools_screen_apply_layout();quick_controls_screen_apply_layout();
        load_cpu_preference();
        pin_lock_restore();
        sim::show_home();
        sim::start_boot(false);
    } else {
        resume_cpu_governor();
    }
    diagnostics_resume();
}
}
#endif

bool power_motion_wake(uint32_t now){
    if(!clock_screen_motion_wake_enabled() || power_shutting_down() || hold.down())return false;
#ifdef TWATCH_SIMULATOR
    if(light_asleep){sim_wake(now,WakeReason::Motion);return true;}
#endif
    if(locked || power_is_asleep() || glance)return false;
    if(off){
        if(glance_cooldown && uint32_t(now-glance_at)<glance_settle_ms)return false;
        glance_cooldown=false;
        apply_idle_lock(now);
        resume_display(true,now);
    }
#ifndef TWATCH_SIMULATOR
    clock_motion_brighten();
#else
    instance.setBrightness(settings_get_brightness());
#endif
    return true;
}

bool power_touch_wake(uint32_t now){
    if(!off || power_shutting_down())return false;
#ifdef TWATCH_SIMULATOR
    if(light_asleep){sim_wake(now,WakeReason::Touch);return true;}
#endif
    if(locked || power_is_asleep())return false;
    apply_idle_lock(now);
    screenon();
    power_note_activity(now);
    return true;
}
void power_button_down(uint32_t now) {
#ifdef TWATCH_SIMULATOR
    if (asleep) { consume_click = true; wake_hold.press(now); return; }
    if (light_asleep) { sim_wake(now); return; }
#endif
    if (requested || hold.armed() || hold.down()) return;
    blank_on_release=false;
    if(glance){
        consume_click=true;
        power_note_activity(now);
        pin_lock_show_unlock();
        return;
    }
    if(off)apply_idle_lock(now);
    power_note_activity(now);
    if (off) {
        consume_click = true;
        screenon();
        power_note_activity(now);
        return;
    }
    consume_click = false;
    hold.press(now);
    consume_click = pin_lock_active();
    if(consume_click){
        blank_on_release=pin_lock_unlock_screen_active();
        if(!blank_on_release)pin_lock_show_unlock();
    }
}
bool power_back_button_down(uint32_t now){
#ifdef TWATCH_SIMULATOR
    if(asleep){wake_hold.press(now);return true;}
    if(light_asleep){sim_wake(now,WakeReason::Back);return true;}
#endif
    if(power_shutting_down() || locked)return true;
    if(glance){
        power_note_activity(now);
        pin_lock_show_unlock();
        return true;
    }
    if(!off){
        if(!pin_lock_active())return false;
        power_note_activity(now);
        return pin_lock_handle_back();
    }
    apply_idle_lock(now);
    screenon();
    power_note_activity(now);
    return true;
}
void power_back_button_up(uint32_t now){
#ifdef TWATCH_SIMULATOR
    if(asleep){if(wake_hold.release(now))sim_wake(now);else wake_hold.reset();return;}
#endif
    if(!off&&!power_is_asleep())power_note_activity(now);
}
void power_back_cancel_press(){
#ifdef TWATCH_SIMULATOR
    if(asleep)wake_hold.reset();
#endif
}
void power_button_up(uint32_t now) {
#ifdef TWATCH_SIMULATOR
    if (asleep) {
        if (wake_hold.release(now)) sim_wake(now);
        else wake_hold.reset();
        return;
    }
#endif
    power_note_activity(now);
    // A PIN-locked press is consumed for navigation, but still supports
    // the normal three-second shutdown hold. Wake presses have no active hold.
    if (hold.release(now)) requested = true;
    else if(blank_on_release && pin_lock_unlock_screen_active())screenoff();
    blank_on_release=false;
}
bool power_allow_click() {
    if (consume_click) { consume_click = false; return false; }
#ifndef TWATCH_SIMULATOR
    if(panel_transition_pending)return false;
#endif
    return !power_shutting_down() && !off && !power_is_asleep() && !pin_lock_active();
}
namespace {
// UI task only. Keep servicing the PMU and display while the notice is visible.
// Shutdown must still proceed if the display or an allocation is unavailable.
bool sleep_notice_visible(uint32_t now){
    static lv_obj_t* overlay=nullptr;
    static uint32_t shown_at=0;
    if(overlay){
        if(!off && uint32_t(now-shown_at)<900)return true;
        screenoff();
        lv_obj_delete(overlay);
        overlay=nullptr;
        return false;
    }
    if(off || !lv_display_get_default())return false;
    auto* layer=lv_layer_sys();
    if(!layer)return false;
    auto* cover=lv_obj_create(layer);
    if(!cover)return false;
    lv_obj_remove_style_all(cover);
    lv_obj_set_size(cover,lv_pct(100),lv_pct(100));
    lv_obj_set_style_bg_color(cover,lv_color_black(),0);
    lv_obj_set_style_bg_opa(cover,LV_OPA_COVER,0);
    lv_obj_clear_flag(cover,LV_OBJ_FLAG_SCROLLABLE);
    auto* label=lv_label_create(cover);
    if(!label){lv_obj_delete(cover);return false;}
    lv_label_set_text_static(label,"Entering deep sleep...");
    lv_obj_set_style_text_color(label,lv_color_white(),0);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_24,0);
    lv_obj_center(label);
    overlay=cover;
    shown_at=now;
    lv_refr_now(nullptr);
    return true;
}
}
void power_tick(uint32_t now, bool check_idle) {
#ifdef TWATCH_SIMULATOR
    if (asleep) { if (wake_hold.update(now)) sim_wake(now); return; }
#endif
    if (power_is_asleep()) {
#ifdef TWATCH_SIMULATOR
        const bool usb_change=check_idle && light_asleep &&
            usb_sleep_guard.power_present()!=sim::hardware.watch.usb_power_present();
        if(usb_change)power_usb_connection_changed(sim::hardware.watch.usb_power_present());
        const bool packet=check_idle && light_asleep && meshtastic_rx_pending();
        if(packet){meshtastic_rx_woke();++lora_wakes;}
        if(check_idle && light_asleep && motion_sim_pending()){
            sim_wake(now,WakeReason::Motion);return;
        }
        if(usb_change || packet || (check_idle && light_asleep && simulated_plan.reason!=WakeReason::None &&
           uint32_t(now-simulated_start)>=simulated_plan.ms)){
            motion_finish_sleep();
            lifecycle.light_exit(now,true,packet?WakeReason::LoRa:usb_change?WakeReason::Power:simulated_plan.reason,
                                 packet||usb_change?0:simulated_plan.grouped);
            light_asleep=false;
            resume_admission();resume_cpu_governor();screenunlock();diagnostics_resume();
            apply_idle_lock(now);
            if(alarm_has_deadline()){status_cache_poll_clock();alarm_tick();}
            timer_service_deadline();
        }
#endif
        return;
    }
#ifndef TWATCH_SIMULATOR
    panel_transition();
#endif
    hold.update(now);
    if(shutdown_target==ShutdownTarget::Sleep && (hold.armed() || requested) && !off){
        if(!locked){diagnostics_pause();pause_cpu_governor();screenlock();}
        if(sleep_notice_visible(now))return;
        screenoff();
    }
    if (requested) { poweroff(); return; }
    if(check_idle && glance && uint32_t(now-glance_at)>=glance_ms){
        screenoff();
        lifecycle.screen(true,now);
        glance_at=now;
        glance_cooldown=true;
        last_idle_attempt=now-500;
    }
    // Only the visible guidance session holds the inactivity deadlines.
    // Leave the configured timeouts and manual power/lock actions untouched.
    if(check_idle && !off && !locked && !glance && power_navigation_active())
        last_activity=last_input=now;
    if(check_idle && !off && !glance && !hold.down() &&
       IdleSleepPolicy::should_blank(now,last_activity,screenoff_timeout,save_enabled,options.delay())){
        screenoff();lifecycle.screen(true,now);
        // Evaluate radio savings immediately. CPU sleep still waits for display drain.
        last_idle_attempt=now-500;
    }
    if(check_idle && !hold.down())apply_idle_lock(now);
#ifdef TWATCH_SIMULATOR
    if(check_idle && motion_sample(now,off) && power_motion_wake(now))return;
#endif
#ifndef TWATCH_SIMULATOR
    // When another service keeps the CPU awake, LilyGo's ISR posts a
    // touch bit. getTouched() reads only that bit, without an I2C transfer.
    // Never schedule a timer or require a running CPU to detect a tap.
    if(check_idle && off && !locked && !requested && instance.hasTouch()){
        // The bit stays latched until the driver sees release. Bound retries
        // for a held contact or bus fault without delaying sleep admission.
        static uint32_t last_touch_read=0;
        if(!instance.getTouched())touch_wake_wait_release=false;
        else if(uint32_t(now-last_touch_read)>=40){
            last_touch_read=now;
            int16_t x[2]{},y[2]{};
            const bool touched=instance.getPoint(x,y,2)!=0;
            if(!touched)touch_wake_wait_release=false;
            else if(!touch_wake_wait_release)power_touch_wake(now);
        }
    }
#endif
    if(check_idle){
        static uint32_t last_battery_check=0;
        if(uint32_t(now-last_battery_check)>=5000){
            last_battery_check=now;
            if(trials.active()){
                if(webpanel_is_running() || usb_sd_is_running())trials.flag("Panel or USB active");
                if(trials.elapsed(now)>=7u*86400000u)trials.flag("Over seven days");
            }
            const auto sample=status_cache_snapshot();
            if(sample.battery_valid)lifecycle.sample_battery(sample.battery_at,sample.battery_percent,sample.charging);
        }
        if(!save_enabled || (!off && !glance)){
            motion_set_idle(false,now);
            radio_power_ble_tick(false);
            // Input and settings changes already restore immediately. Check
            // late station starts and driver drift without polling every frame.
            static uint32_t last_check=0;
            if(uint32_t(now-last_check)>=500){
                last_check=now;
                restore_idle();
            }
            return;
        }
        // A Panel session holds the watch awake even between requests.
        const auto owner=radio_session_active();
        const bool panel=webpanel_is_running() || owner==RadioSession::Panel;
        const bool session=panel || owner!=RadioSession::None;
        const bool usb=usb_sd_is_running() || usb_sd_preparing() || usb_sd_stop_pending();
        const bool job=radio_job_busy() || radio_control_driver_busy() ||
                       scan_radio_running() || api_client_running();
        const bool eligible=IdleSleepPolicy::due(now,last_activity,save_enabled,options.delay()) &&
                            !hold.down() && !power_shutting_down();
        // GPIO8 also drives the normal LilyGo event loop. A busy CPU, radio,
        // Panel or USB lease must not force the accelerometer back to 10 Hz.
        motion_set_idle(eligible,now);
        // Background jobs suspend idle polling without resetting user inactivity.
        lifecycle.saving(eligible && !panel && !usb,now);
        // Do not restore the rail on silent timer wakes or a Wi-Fi job.
        radio_control_nfc_idle(options.nfc && eligible && !panel && !usb);
        gps_manager_smart_idle(options.gps && eligible && !panel && !usb);
        radio_power_ble_tick(eligible && options.bluetooth && !usb && !job && !session);
        if(!eligible || panel || usb)restore_smart_clock();
        else if(options.adaptive_cpu && (job || session || ble_link_transferring()))smart_clock_tick(now,true);
        if(!eligible || usb || job || session){
            radio_control_idle_reset();
            const uint32_t busy=(usb?BlockUsb:0u) | (job?BlockJob:0u) |
                (panel?BlockPanel:session?BlockRadio:0u);
            idle_allowed=false;
            // Admission selects the modem policy synchronously. Verify slow jobs and
            // newly started drivers at most twice per second while unchanged.
            static uint32_t last_demand=0, prior_busy=UINT32_MAX;
            static bool ok=true;
            if(busy!=prior_busy || uint32_t(now-last_demand)>=500){
                last_demand=now;
                prior_busy=busy;
                const auto why=panel?RadioPowerReason::Panel:usb?RadioPowerReason::Usb:
                    session?RadioPowerReason::Session:job?RadioPowerReason::Job:RadioPowerReason::Input;
                ok=restore_idle(why);
            }
            const uint32_t blocks=(eligible?busy:0u) | (ok?0u:BlockDriver);
            if(blocks!=lifecycle.blockers()){
                lifecycle.observe(blocks,now);
                lifecycle.idle_blocked(blocks);
            }
            return;
        }
        // Hardware checks include PMU reads. Keep them out of the fast path.
        if(uint32_t(now-last_idle_attempt)<500)return;
        last_idle_attempt=now;
        uint32_t drivers=0;
        auto blockers=idle_blockers(&drivers);
        if(blockers&BlockStorage){
            storage_release_image_cache();
            if(storage_idle() && !storage_needs_remount() && !maps::search_build_running())blockers&=~BlockStorage;
        }
        if(radio_control_driver_busy()){
            restore_idle();
            lifecycle.observe(BlockJob,now);
            lifecycle.idle_blocked(BlockJob);
            return;
        }
        const auto mode=WiFi.getMode();
        const bool station=mode==WIFI_STA && WiFi.status()==WL_CONNECTED;
        const bool ble=mode==WIFI_OFF && radio_control_powered(RadioKind::Bluetooth);
        const auto decision=IdleSleepPolicy::decide(options,blockers,lifecycle.idle_due(now),station,ble);
        if(decision.sleep){
            radio_control_idle_reset();
            lightsleep(); // recheck under exclusive admission
            if(!light_asleep && off)lifecycle.observe(lifecycle.blockers(),millis());
            return;
        }
        if(options.adaptive_cpu){
            // A cooperative data transport distinguishes routine work from
            // a burst. Unknown leases stay protected at full speed.
            const bool ble_demand=ble_link_active()?
                (ble_link_transferring() || ble_stack_user_count()>1 || ble_scan_active()):radio_power_ble_busy();
            const bool protect=(blockers&(BlockStorage|BlockAudio|BlockAddon|BlockDeadline|BlockDriver)) ||
                ble_demand;
            smart_clock_tick(now,protect);
        }
        const bool ok=radio_power_request(RadioKind::Wifi,
            decision.modem?RadioPowerAction::Reduce:RadioPowerAction::Restore,
            decision.modem?RadioPowerReason::Idle:RadioPowerReason::Normal);
        wifi_manager_idle_link(options.wifi && mode==WIFI_STA &&
            !(blockers&(BlockUsb|BlockPanel|BlockJob|BlockDriver|BlockAddon)),now);
        // Advertising can slow even when the UI must keep polling. An idle
        // manual controller alone saves nothing if polling cannot slow.
        const bool reduce_ble=ble && options.bluetooth && (decision.slow || mouse_hid_is_running() || ble_link_idle()) &&
            !(blockers&(BlockUsb|BlockPanel|BlockJob|BlockDriver|BlockAddon));
        const bool ble_ok=radio_power_request(RadioKind::Bluetooth,
            reduce_ble?RadioPowerAction::Reduce:RadioPowerAction::Restore,
            reduce_ble?RadioPowerReason::Idle:RadioPowerReason::Normal);
        idle_allowed=decision.slow && ok && (!ble || (reduce_ble && ble_ok));
        idle_station=idle_allowed && station && blockers==BlockRadio;
        if(!ok)blockers|=BlockDriver;
        lifecycle.observe(blockers,now);
        // Record idle Auto radios for diagnosis only. A retained link or a
        // pending connection can be intentional, so never revoke its lease.
        const bool ble_on=radio_control_powered(RadioKind::Bluetooth);
        const bool auto_ble=ble_on && radio_mode(RadioKind::Bluetooth)==RadioMode::Auto && !radio_power_ble_busy();
        const bool auto_wifi=mode==WIFI_STA && !station && radio_mode(RadioKind::Wifi)==RadioMode::Auto;
        const bool nfc_on=nfc_reader_powered();
        const uint32_t radios=drivers | (auto_ble?128u:0u) | (auto_wifi?256u:0u) | (mode!=WIFI_OFF?1u:0u) |
            (ble_on?2u:0u) |
            (gps_screen_is_powered()?4u:0u) | (nfc_on?8u:0u) |
            (meshtastic_is_active() || pager_is_running() || subghz_active()?16u:0u);
        lifecycle.idle_blocked(blockers,radios);
        if(glance || (blockers&(BlockJob|BlockDriver|BlockAddon|BlockUsb|BlockPanel|BlockI2c|BlockSpi)))
            radio_control_idle_reset();
        else radio_control_idle_sample(now,options.bluetooth,nfc_on,(drivers&16u)!=0);
    }
}
void power_cancel_press() {
#ifdef TWATCH_SIMULATOR
    if (asleep) { wake_hold.reset(); return; }
#endif
    if (hold.armed()) requested = true;
    else hold.reset();
    consume_click = false;
    blank_on_release=false;
}

#ifndef TWATCH_SIMULATOR
namespace {
// The PMIC has no native three-second long-press wake (its long IRQ tops out
// at 2.5 s). Wake the MCU on the falling edge, but leave display/rails asleep
// and qualify the hold BEFORE normal SDK startup. A rejected tap re-arms
// deep sleep without initializing the display, SD or radios.
constexpr uint8_t key_down_mask = uint8_t(XPOWERS_AXP2101_PKEY_NEGATIVE_IRQ >> 8);
constexpr uint8_t key_up_mask = uint8_t(XPOWERS_AXP2101_PKEY_POSITIVE_IRQ >> 8);
int key_status() {
    Wire.beginTransmission(AXP2101_SLAVE_ADDRESS);
    Wire.write(uint8_t(XPOWERS_AXP2101_INTSTS2));
    if (Wire.endTransmission(false) != 0) return -1;
    if (Wire.requestFrom(uint8_t(AXP2101_SLAVE_ADDRESS), uint8_t(1)) != 1) return -1;
    return Wire.read();
}
bool clear_key_status(uint8_t mask) {
    Wire.beginTransmission(AXP2101_SLAVE_ADDRESS);
    Wire.write(uint8_t(XPOWERS_AXP2101_INTSTS2));
    Wire.write(mask);
    return Wire.endTransmission() == 0;
}
void reject_wake(uint8_t observed) {
    // W1C only observed edges: a newly arriving press must remain pending.
    if (!clear_key_status(observed & (key_down_mask | key_up_mask))) return;
    Wire.end();
    pinMode(SDA, OPEN_DRAIN);
    pinMode(SCL, OPEN_DRAIN);
    if(arm_power_wakeup())esp_deep_sleep_start();

}
}
void power_boot_gate() {
    esp_register_shutdown_handler(rom_download_shutdown);
    if (deep_wake_cookie != deep_wake_magic ||
        esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_EXT1) {
        deep_wake_cookie = 0;
        last_shutdown_ms=last_shutdown_blockers=0;
        return;
    }
    const bool back_wake=esp_sleep_get_ext1_wakeup_status() & back_wake_mask;
    rtc_gpio_hold_dis(GPIO_NUM_0);
    rtc_gpio_deinit(GPIO_NUM_0);
    pinMode(0,INPUT_PULLUP);
    if(back_wake){
        while(digitalRead(0)==LOW && esp_timer_get_time()<int64_t(PowerHold::hold_ms)*1000)
            delay(10);
        if(esp_timer_get_time()<int64_t(PowerHold::hold_ms)*1000 && arm_power_wakeup())
            esp_deep_sleep_start();
        deep_wake_cookie=0;consume_click=true;
        return;
    }
    Wire.begin(SDA, SCL);
    Wire.setTimeOut(50);
    int status = key_status();
    if (status >= 0) {
        // Both edges already latched means the press ended before boot.
        if (!(status & key_down_mask) || (status & key_up_mask)) {
            reject_wake(uint8_t(status));
        } else {
            // Measure from MCU wake (startup latency is included as far as
            // the ESP timer permits). Never clear a release before sampling.
            while (esp_timer_get_time() < int64_t(PowerHold::hold_ms) * 1000) {
                status = key_status();
                if (status < 0) break; // recover normally if PMIC I2C fails
                if (status & key_up_mask) { reject_wake(uint8_t(status)); break; }
                delay(10);
            }
        }
    }
    // An I2C fault must not permanently trap the watch in an off state.
    deep_wake_cookie = 0;
    consume_click = true;
    Wire.end();
}
#else
void power_boot_gate() {}
#endif

void power_idwallet_brightness(bool enabled){
    if(!power_screen_off()&&!power_is_asleep()&&!power_shutting_down())
        instance.setBrightness(enabled?DEVICE_MAX_BRIGHTNESS_LEVEL:settings_get_brightness());
}
