#pragma once
#include <lvgl.h>

// Shared phone-style edge navigation. Install only on the watch's pointer input.
enum class EdgeAction { None, Home, QuickControls };
void edge_navigation_install(lv_obj_t* home, bool (*navigate)(EdgeAction));
void edge_navigation_tick();
bool edge_navigation_candidate();
void edge_navigation_cancel(); // physical buttons/new interaction supersede a pending edge action

// A navigation gesture owns its entire contact, including the eventual
// release on an ordinary toggle/tile and any newly displayed screen.
inline void edge_navigation_consume_gesture(lv_event_t* e){
    if(auto* input=lv_event_get_indev(e))lv_indev_wait_release(input);
}
