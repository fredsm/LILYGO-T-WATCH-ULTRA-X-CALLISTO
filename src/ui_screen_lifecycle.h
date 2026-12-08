#pragma once
#include <lvgl.h>

// UI-only timers should not wake LVGL for an unloaded screen.
// Services that must continue off-screen retain their own worker/timer.
inline lv_timer_t* ui_screen_timer(lv_obj_t* root, lv_timer_cb_t cb, uint32_t period) {
    auto* timer = lv_timer_create(cb, period, nullptr);
    if (!timer) return nullptr;
    lv_timer_pause(timer);
    lv_obj_add_event_cb(root, [](lv_event_t* e) {
        auto* t = static_cast<lv_timer_t*>(lv_event_get_user_data(e));
        lv_timer_resume(t);
        lv_timer_reset(t);
    }, LV_EVENT_SCREEN_LOADED, timer);
    lv_obj_add_event_cb(root, [](lv_event_t* e) {
        lv_timer_pause(static_cast<lv_timer_t*>(lv_event_get_user_data(e)));
    }, LV_EVENT_SCREEN_UNLOADED, timer);
    lv_obj_add_event_cb(root, [](lv_event_t* e) {
        if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;
        lv_timer_delete(static_cast<lv_timer_t*>(lv_event_get_user_data(e)));
    }, LV_EVENT_DELETE, timer);
    return timer;
}
