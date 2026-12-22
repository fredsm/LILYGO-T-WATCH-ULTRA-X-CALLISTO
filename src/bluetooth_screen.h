#pragma once
#include <lvgl.h>

// Status / power-control screen for the Bluetooth (BLE) radio. Sits
// between the WiFi and NFC screens in the power-button rotation,
// mirroring the layout of the GPS / LoRa / WiFi radio screens.
//
// Note: this is *not* the BT scan-chart screen — that's `bt_analyze_screen`
// reached from the Tools menu. This screen only governs the radio's power
// state (via the bluetooth_manager refcount) and surfaces live state.

void bluetooth_screen_create();
void bluetooth_screen_show();
bool bluetooth_screen_is_active();
bool bluetooth_screen_is_powered();
// Setup dialog is local-only and is cancelled on leaving the screen.
bool bluetooth_screen_pairing_visible();
bool bluetooth_screen_pairing_allowed();
bool bluetooth_screen_setup_visible();

// UI wrapper; the manual power claim lives in Bluetooth Manager.
void bluetooth_screen_set_powered(bool on);
