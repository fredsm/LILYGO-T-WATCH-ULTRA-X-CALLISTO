#pragma once
void addon_manager_screen_show(bool from_settings=false);
bool addon_manager_screen_back();
void addon_manager_screen_tick();
// Phase 3: returns false (no runtime); later engines may claim a verified route.
bool addon_manager_launch(const char* reference);
