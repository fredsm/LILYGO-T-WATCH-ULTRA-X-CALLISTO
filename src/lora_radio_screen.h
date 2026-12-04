#pragma once
void lora_radio_screen_create();
void lora_radio_screen_show();
void lora_radio_screen_stop();
bool lora_radio_screen_is_active();
bool lora_radio_screen_back();

#include "radio_tool_ui.h"
void lora_radio_show_page(RadioToolUI::Page page);
