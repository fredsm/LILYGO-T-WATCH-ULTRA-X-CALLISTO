#pragma once
#include <lvgl.h>

// Shared phone-style edge navigation. Install only on the watch's pointer input.
enum class EdgeAction { None, Home, QuickControls };
void edge_navigation_install(lv_obj_t* home, bool (*navigate)(EdgeAction));
void edge_navigation_tick();
void edge_navigation_cancel(); // physical buttons/new interaction supersede a pending edge action
