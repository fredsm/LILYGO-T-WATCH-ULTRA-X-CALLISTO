#pragma once
#include <lvgl.h>

void lora_screen_create();
void lora_screen_show();
bool lora_screen_is_active();
bool lora_screen_is_powered();

// Shared by the status screen and quick controls.
void lora_screen_set_powered(bool on);
