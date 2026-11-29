#pragma once
#include <lvgl.h>

// Original, static vector-style artwork: no decoded bitmap buffers or
// animations. Both screens use exactly the same graphics on device and host.
lv_obj_t* tech_clock_art_create(lv_obj_t* parent); // 200 x 200
lv_obj_t* tech_boot_art_create(lv_obj_t* parent);  // 320 x 320
