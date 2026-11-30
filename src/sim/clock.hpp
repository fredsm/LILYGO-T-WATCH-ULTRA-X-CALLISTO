#pragma once
#include <lvgl.h>
namespace sim {
lv_obj_t* create_clock();
lv_obj_t* create_boot_splash();
void refresh_clock();
void install_edge_navigation();
void refresh_status_icons();
void power_button_click();
void back_button_click();
void back_button_hold();
}
