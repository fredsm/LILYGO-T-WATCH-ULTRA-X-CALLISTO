#pragma once
#include "radio_manager.h"

namespace WifiPower {
constexpr uint16_t listen_beacons=10;
constexpr uint32_t cooldown_ms=5000, fallback_ms=300000;
// Unsigned elapsed time also works across millis() rollover.
constexpr uint32_t remaining(uint32_t now,uint32_t start,uint32_t duration){
    return uint32_t(now-start)<duration?duration-uint32_t(now-start):0;
}
}

// UI policy and admitted workers share the radio transition lock. Restore
// returns Wi-Fi to the awake baseline. A reduced radio still blocks CPU sleep.
enum class RadioPowerAction : uint8_t { Restore, Reduce, Suspend, Performance };
enum class RadioPowerState : uint8_t { Off, Active, Reduced, Suspended, Transition, Performance };
enum class RadioPowerReason : uint8_t { Normal, Idle, Input, Job, Panel, Session, Usb, Disabled, LostLink, Driver, Cooldown, Fallback };
struct RadioPowerStatus {
    RadioMode mode=RadioMode::Off;
    RadioPowerState state=RadioPowerState::Off;
    bool powered=false, can_reduce=false, can_suspend=false;
    const char* requested="Inactive";
    const char* actual="Inactive";
    const char* last_error="None";
    const char* last_demand="None";
    uint32_t retry_ms=UINT32_MAX;
    bool connected=false;
    const char* consumer="None";
    uint32_t owners=0; // GPS client mask or NFC owner ID
    RadioJob job=RadioJob::None;
    RadioSession session=RadioSession::None;
    bool panel=false; // LAN Panel shares an existing station
    RadioPowerReason reason=RadioPowerReason::Normal;
    RadioPowerReason last_wake=RadioPowerReason::Normal;
    uint32_t reductions=0, restores=0, failures=0, reconnects=0;
    uint64_t reduced_ms=0, normal_ms=0, performance_ms=0;
    uint32_t cooldown_ms=0, fallback_ms=0, fallbacks=0;
};
void radio_power_init();
// UI task only. A new consumer vetoes slow polling immediately, even
// between the regular half-second idle evaluations.
bool radio_power_ble_busy();
void radio_power_ble_tick(bool allow_saving);
void radio_power_ble_pause_accounting();
RadioPowerStatus radio_power_status(RadioKind kind);
bool radio_power_request(RadioKind kind,RadioPowerAction action,RadioPowerReason reason);
const char* radio_power_reason(RadioPowerReason reason);
const char* radio_power_state(RadioPowerState state);
// Called under RadioTransition to discard stale state on driver shutdown.
void radio_power_wifi_stopped();
