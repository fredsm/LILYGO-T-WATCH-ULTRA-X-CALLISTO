#pragma once
#include <lvgl.h>
void quick_controls_screen_create();
void quick_controls_screen_show();
void quick_controls_overlay_show(bool (*return_home)());
bool quick_controls_dismiss();
void quick_controls_dismiss_swipe();
bool quick_controls_closing();
bool quick_controls_screen_is_active();
void quick_controls_screen_refresh();

void quick_controls_screen_apply_layout();
