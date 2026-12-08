#pragma once
#include <lvgl.h>

// UI owner only. Defer decorative/report updates during touch and momentum,
// but never use this to defer hardware, radio, storage or security services.
inline bool ui_scroll_busy(){
    auto* display=lv_display_get_default();
    if(!display||lv_display_get_inactive_time(display)<500)return true;
    for(auto* input=lv_indev_get_next(nullptr);input;input=lv_indev_get_next(input))
        if(lv_indev_get_type(input)==LV_INDEV_TYPE_POINTER&&
           (lv_indev_get_state(input)==LV_INDEV_STATE_PRESSED||lv_indev_get_scroll_obj(input)))return true;
    return false;
}
