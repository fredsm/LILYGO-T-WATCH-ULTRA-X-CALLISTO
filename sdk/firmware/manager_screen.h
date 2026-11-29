#pragma once
void addon_manager_screen_show(bool from_settings=false);
bool addon_manager_screen_back();
#ifdef TWATCH_SIMULATOR
void addon_manager_screen_close();
#endif
void addon_manager_screen_tick();
// Claim an eligible JSON route; Lua and ELF remain dormant.
bool addon_manager_launch(const char* reference);

void addon_manager_launch_failed(const char* detail);
