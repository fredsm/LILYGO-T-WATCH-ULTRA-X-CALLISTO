#pragma once
#include <stdint.h>
#include "power_lifecycle.h"
#include "cpu_governor.h"

// Reusable power primitives. Screen lock is an input lock, not authentication.
void screenlock();
void screenunlock();
void screenoff();
void screenon();
void power_alert_wake(); // alarm/timer illumination never extends PIN inactivity
// Touch wakes a blank display with or without PIN lock. Deep sleep ignores it.
bool power_touch_wake(uint32_t now);
// UI task only. Motion never unlocks the watch or wakes deep sleep.
bool power_motion_wake(uint32_t now);
void lightsleep(); // retentive standby, only when peripherals and deadlines permit
void poweroff();   // user-facing full power-off action
void deepsleep();  // full power-off; Power or Back wakes with a three-second hold
bool power_screen_locked();
bool power_navigation_active();
bool power_screen_off();
bool power_motion_glance();
bool power_is_asleep();
bool power_shutting_down();
PowerLifecycleStats power_lifecycle_stats();
// Watch UI owns trial controls. Reading reports never initiates I2C.
const BatteryTrials& power_trials();
uint32_t power_trial_elapsed();
const char* power_trial_toggle();
void power_trial_cancel();
void power_sample_battery();
void power_set_save_enabled(bool enabled);
PowerMode power_mode();
bool power_save_enabled();
PowerOptions power_options();
void power_set_options(const PowerOptions& options);
bool power_idle_allowed();
uint32_t power_idle_wait_ms(uint32_t now);
void power_init();
// UI only. Providers must not do I/O, launch work or mutate the registry.
bool power_register_wake(WakeRegistry::Provider provider);
void power_unregister_wake(WakeRegistry::Provider provider);
void power_usb_connection_changed(bool attached); // UI task: PMU USB attach/detach
void power_panel_changed(); // UI task, after publishing session start or stop
void power_boot_gate(); // early firmware boot: qualify deep-sleep wake before UI init
void power_note_activity(uint32_t now);
// Merge LVGL input age without replacing newer button activity.
bool power_note_display_activity(uint32_t now, uint32_t inactive_ms);
constexpr uint32_t POWER_DEFAULT_SCREENOFF_MS = 60000;
constexpr uint32_t POWER_DEFAULT_AUTOLOCK_MS = 300000;
void power_set_autolock_timeout(uint32_t ms, uint32_t now);
uint32_t power_get_autolock_timeout();
// True when Back was consumed by wake or PIN-locked navigation.
bool power_back_button_down(uint32_t now);
void power_back_button_up(uint32_t now);
void power_back_cancel_press();
enum class ShutdownTarget { Sleep, Restart, Bootloader };
// Queue the action for power_tick so shutdown never runs inside an LVGL callback.
void power_request_shutdown(ShutdownTarget target);
constexpr uint32_t POWER_BOOTLOADER_DRAIN_TIMEOUT_MS=15000;
void power_set_screenoff_timeout(uint32_t ms, uint32_t now);
uint32_t power_get_screenoff_timeout();
bool power_allow_click(); // consume the wake press instead of navigating
void power_button_down(uint32_t now);
void power_button_up(uint32_t now);
void power_tick(uint32_t now, bool check_idle = true);
void power_cancel_press();

// CPU policy. Zero denotes Auto; runtime changes never persist the preference.
constexpr uint32_t CPU_DEFAULT_MHZ = 240;
constexpr uint32_t CPU_AUTO = 0;
bool setCpuFrequency(uint32_t mhz);
uint32_t getCpuFrequency();
bool increaseCpuFrequency(); // one step, saturates at 240 MHz
bool decreaseCpuFrequency(); // one step, saturates at 80 MHz
bool restoreCpuFrequency();  // restore the user's saved preference
bool setCpuFrequencyPreference(uint32_t mhz); // CPU_AUTO or a fixed rate
uint32_t getPreferredCpuFrequency();
bool cpuAutomaticEnabled();
// Last sampled utilization (0..100), or -1 when sampling is not active.
int getCpuLoad(unsigned core);

// Per-boot metrics include temporary Smart Power scaling of fixed preferences.
CpuGovernorStats cpu_governor_stats();
// Temporary scan-screen illumination; never changes saved brightness.
void power_idwallet_brightness(bool enabled);
