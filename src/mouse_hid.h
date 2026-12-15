#pragma once
#include <stdint.h>

// BLE HID mouse — advertises the watch as a Bluetooth mouse so a computer can
// pair with it and receive pointer input driven from the touchscreen trackpad.

// HID button bitmask values.
enum {
    MOUSE_BTN_LEFT   = 0x01,
    MOUSE_BTN_RIGHT  = 0x02,
    MOUSE_BTN_MIDDLE = 0x04,
};

// Claim the radio and queue checked asynchronous HID registration.
// False means admission/setup failed; true may still be starting.
bool mouse_hid_start();
void mouse_hid_stop();
void mouse_hid_tick();           // UI owner, including when screen is hidden
bool mouse_hid_linked(); // includes pairing, before subscription
void mouse_hid_idle(bool idle);
bool mouse_hid_slow_advertising();
uint32_t mouse_hid_slow_entries();
uint32_t mouse_hid_power_failures();
bool mouse_hid_is_running();     // includes startup and cleanup
bool mouse_hid_is_starting();
bool mouse_hid_is_stopping();
bool mouse_hid_is_connected();   // encrypted and subscribed to reports

// Send a relative pointer movement (clamped to the HID ±127 range).
void mouse_hid_move(int dx, int dy);
// Press then release the given button mask (a full click).
void mouse_hid_click(uint8_t buttons);
// Relative scroll-wheel step (clamped to ±127).
void mouse_hid_scroll(int wheel);
