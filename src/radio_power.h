#pragma once
#include "radio_manager.h"

// UI-owned requests. Unsupported transitions fail closed. A reduced radio
// is still powered and cannot grant permission for CPU light sleep.
enum class RadioPowerAction : uint8_t { Restore, Reduce, Suspend, Performance };
enum class RadioPowerState : uint8_t { Off, Active, Reduced, Suspended, Transition };
enum class RadioPowerReason : uint8_t { Normal, Idle, Input, Job, Panel, Session, Usb, Disabled, LostLink, Driver };
struct RadioPowerStatus {
    RadioMode mode=RadioMode::Off;
    RadioPowerState state=RadioPowerState::Off;
    bool powered=false, can_reduce=false, can_suspend=false;
    const char* consumer="None";
    uint32_t owners=0; // GPS client mask or NFC owner ID
    RadioJob job=RadioJob::None;
    RadioSession session=RadioSession::None;
    bool panel=false; // LAN Panel shares an existing station
    RadioPowerReason reason=RadioPowerReason::Normal;
    RadioPowerReason last_wake=RadioPowerReason::Normal;
    uint32_t reductions=0, restores=0, failures=0, reconnects=0;
    uint64_t reduced_ms=0;
};
void radio_power_init();
RadioPowerStatus radio_power_status(RadioKind kind);
bool radio_power_request(RadioKind kind,RadioPowerAction action,RadioPowerReason reason);
const char* radio_power_reason(RadioPowerReason reason);
const char* radio_power_state(RadioPowerState state);
// Called under RadioTransition when the driver stops. Never replay a
// borrowed power setting against a new driver instance.
void radio_power_wifi_stopped();
