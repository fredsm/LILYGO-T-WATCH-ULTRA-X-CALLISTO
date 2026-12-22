#pragma once
#include <stdint.h>

// Configured permission is independent from hardware activity. Managers
// own power transitions and lease cleanup; this is the admission policy.
// Keep the original three IDs stable for existing NVS records.
enum class RadioKind : uint8_t { Wifi, Bluetooth, LoRa, Gps, Nfc, Count };
constexpr unsigned RADIO_KIND_COUNT=static_cast<unsigned>(RadioKind::Count);
enum class RadioMode : uint8_t { Auto, On, Off };
RadioMode radio_mode(RadioKind kind);
void radio_set_mode_policy(RadioKind kind, RadioMode mode);
bool radio_mode_allows(RadioKind kind);
void radio_set_usb_spi_paused(bool paused);
bool radio_usb_spi_paused();
const char* radio_mode_name(RadioMode mode);

enum class RadioJob : uint8_t { None, Weather, TimeSync, Adsb, Voice, Layout, Addon, WifiDiscovery, WifiMonitor, WifiConnect, ApiClient, Maps, GpsAssist, GpsExternal };
enum class RadioSession : uint8_t { None, Survey, ESPNow, Panel };
enum class RadioAction : uint8_t { WifiUp, WifiChange, WifiDown, BleUp, BleDown };
enum class RadioFailure : uint8_t { None, Busy, OtherRadio, Suspended, LockTimeout, Driver, LowMemory, Disabled };
struct RadioStats {
    RadioJob job = RadioJob::None;
    bool suspended = false;
    uint32_t job_ms = 0, completed = 0, rejected = 0, lock_timeouts = 0;
    uint32_t wifi_calls = 0, ble_calls = 0, failures = 0;
    uint32_t wifi_max_us = 0, ble_max_us = 0;
    RadioFailure last_failure = RadioFailure::None;
    const char* last_stage = "-"; // static string literals only
    int32_t last_error = 0;
    uint32_t failure_free = 0, failure_largest = 0;
};
void radio_manager_init();
// Called under RadioTransition, outside the metadata spinlock. A power hint
// may adjust an existing station but must never start a driver or touch UI.
using RadioDemandHook=void(*)(RadioJob,RadioSession);
void radio_set_demand_hook(RadioDemandHook hook);
// Register from the UI task; only that task may synchronously yield.
using RadioBleYieldHook=bool(*)(bool ui);
void radio_set_ble_yield_hook(RadioBleYieldHook hook);
void radio_clear_failure();
void radio_note_failure(RadioFailure reason, const char* stage, int32_t error=0);
const char* radio_failure_name(RadioFailure reason);
bool radio_transition_enter();
void radio_transition_leave();
struct RadioTransition {
    RadioTransition(): acquired(radio_transition_enter()) {}
    ~RadioTransition(){if(acquired)radio_transition_leave();}
    RadioTransition(const RadioTransition&) = delete;
    RadioTransition& operator=(const RadioTransition&) = delete;
    explicit operator bool() const {return acquired;}
private:
    bool acquired;
};
// Called under the transition lock, using current driver state.
bool radio_action_allowed(RadioAction action, bool wifi_initialized, bool ble_initialized);
void radio_action_record(RadioAction action, bool success, uint64_t elapsed_us);
bool radio_session_begin(RadioSession session);
void radio_session_end(RadioSession session);
RadioSession radio_session_active();
bool radio_job_begin(RadioJob job);
void radio_job_end(RadioJob job);
bool radio_job_busy();
void radio_manager_suspend(bool suspend);
RadioStats radio_manager_stats();
const char* radio_job_name(RadioJob job);
