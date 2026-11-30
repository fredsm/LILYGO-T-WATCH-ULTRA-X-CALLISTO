#pragma once
#include <lvgl.h>
void quick_controls_screen_create();
void quick_controls_screen_show();
bool quick_controls_screen_is_active();
// Animate only Quick Controls -> watch face. Other exits remain immediate.
bool quick_controls_screen_close_to(lv_obj_t* home);
bool quick_controls_screen_closing();
void quick_controls_screen_refresh();

void quick_controls_screen_apply_layout();
