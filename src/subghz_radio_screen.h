#pragma once
void subghz_radio_screen_create();
void subghz_radio_screen_show();
void subghz_radio_screen_stop();
bool subghz_radio_screen_is_active();
bool subghz_radio_screen_back();

#include "radio_tool_ui.h"
void subghz_radio_show_page(RadioToolUI::Page page);
