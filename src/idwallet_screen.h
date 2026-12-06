#pragma once
void idwallet_screen_create();
void idwallet_screen_show();
bool idwallet_screen_is_active();
// Allow ordinary card content only; never capture a sensitive card or editor.
bool idwallet_screen_capture_allowed();
bool idwallet_screen_back();
void idwallet_screen_stop();
void idwallet_screen_power_hidden();
