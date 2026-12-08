#pragma once
#include <lvgl.h>

// LVGL's scroll throw is the percentage of momentum lost per step, not
// a speed multiplier. Lowering 10% (LVGL default) to 7% lets a deliberate
// flick travel farther while retaining the original tap/drag threshold.
constexpr uint8_t WATCH_SCROLL_FRICTION = 7;
inline void watch_scroll_tune(lv_indev_t* input){
    if(input&&lv_indev_get_type(input)==LV_INDEV_TYPE_POINTER)
        lv_indev_set_scroll_throw(input,WATCH_SCROLL_FRICTION);
}
