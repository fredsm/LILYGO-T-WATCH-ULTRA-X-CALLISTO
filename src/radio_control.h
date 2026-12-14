#pragma once
#include "radio_manager.h"

// UI-task lifecycle coordinator. A mode is persisted separately from the
// actual driver state. Off closes admission before requesting teardown.
void radio_control_load();
void radio_control_begin(bool recovery = false);
bool radio_control_set_mode(RadioKind kind, RadioMode mode);
void radio_control_tick();
// UI only. Release an unused disconnected Auto station via the existing worker.
bool radio_control_release_idle_wifi();
bool radio_control_usb_pause(); // refuse active SPI consumers, preserve idle power state
void radio_control_usb_resume();
bool radio_control_pending(RadioKind kind);
bool radio_control_driver_busy();
bool radio_control_powered(RadioKind kind);
const char* radio_control_status(RadioKind kind);
RadioMode radio_control_next(RadioMode mode);
