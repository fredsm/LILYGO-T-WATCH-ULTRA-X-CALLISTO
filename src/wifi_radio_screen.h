#pragma once
#include <lvgl.h>
// Radio navigation aliases for the core WiFi power/scan/connect screen.
void wifi_radio_screen_create();
void wifi_radio_screen_show();
bool wifi_radio_screen_is_active();
bool wifi_radio_screen_is_powered();
void wifi_radio_screen_set_powered(bool on);
