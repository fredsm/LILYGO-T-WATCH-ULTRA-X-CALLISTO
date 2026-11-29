#pragma once
#include <lvgl.h>

void layout_manager_screen_create();
void layout_manager_screen_show();
void layout_manager_screen_show_from_settings();
bool layout_manager_screen_is_active();
bool layout_manager_screen_back();
// UI-owned completion service; downloads may finish on any screen.
void layout_manager_screen_tick();

void layout_manager_screen_return_from_shortcuts();
