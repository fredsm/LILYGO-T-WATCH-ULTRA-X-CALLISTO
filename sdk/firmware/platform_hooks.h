#pragma once
#include <stdint.h>
// Optional adapter boundary. Only a future trusted add-on manager may attach
// an instance; normal boot does not allocate Transport or start any task.
namespace twatch::sdk {class Transport;class LvglRenderer;}
// SDK is always enabled in an SDK firmware build; desktop can toggle it.
bool addon_sdk_enabled();
#ifdef TWATCH_SIMULATOR
void addon_sdk_set_enabled(bool enabled);
#endif
bool addon_sdk_attach(twatch::sdk::Transport&,twatch::sdk::LvglRenderer&);
bool addon_sdk_detach(twatch::sdk::Transport&);
bool addon_sdk_detach(); // manager must first stop and join dispatcher/worker
uint64_t addon_sdk_monotonic_ms();
void addon_sdk_ui_tick();
void addon_sdk_power_hidden(bool locked);
bool addon_sdk_handle_back(bool physical_back=false);
bool addon_sdk_request_home();
bool addon_sdk_sleep_blocked();
bool addon_sdk_shutdown_poll();

bool addon_sdk_foreground_screen_active();

bool addon_sdk_maps_return();
