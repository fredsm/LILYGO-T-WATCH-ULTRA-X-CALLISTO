#pragma once
#include "radio_manager.h"

// UI-task lifecycle coordinator. A mode is persisted separately from the
// actual driver state. Off closes admission before requesting teardown.
void radio_control_load();
void radio_control_begin(bool recovery = false);
bool radio_control_set_mode(RadioKind kind, RadioMode mode);
void radio_control_tick();
// UI task only. Bits match RadioKind. Only count sustained, consecutive samples.
struct IdleRadioStats {
    uint32_t episodes=0,released=0,skipped=0;
    uint8_t current=0, last=0;
};
IdleRadioStats radio_control_idle_stats();
void radio_control_idle_reset();
void radio_control_idle_sample(uint32_t now,bool allow_ble_release,bool nfc_on,bool lora_on);
// UI policy only. Actual rail transitions run in the normal reconciliation pass.
void radio_control_nfc_idle(bool saving);
bool radio_control_nfc_saving();
// UI only. Release an unused disconnected Auto station via the existing worker.
bool radio_control_release_idle_wifi();
bool radio_control_usb_pause(); // refuse active SPI consumers, preserve idle power state
void radio_control_usb_resume();
bool radio_control_pending(RadioKind kind);
bool radio_control_driver_busy();
bool radio_control_powered(RadioKind kind);
const char* radio_control_status(RadioKind kind);
RadioMode radio_control_next(RadioMode mode);
