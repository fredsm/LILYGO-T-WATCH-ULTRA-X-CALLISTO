#pragma once
#include <lvgl.h>

void nfc_screen_create();
void nfc_screen_show();
bool nfc_screen_is_active();
bool nfc_screen_worker_ready();
void nfc_screen_worker(); // call from loop() — no-op when idle

// Shared by the status screen and quick controls.
void nfc_screen_set_powered(bool on);

void nfc_tools_show();
void nfc_tools_stop();
// Clear a displayed result without cancelling an interactive wait.
void nfc_screen_clear_result();
void nfc_tools_return();
bool nfc_tools_back();

void nfc_tools_prepare();
