#pragma once
#include <lvgl.h>

// Slippy-tile map screen for the Meshtastic flow (between NODES and SEND
// MESSAGE). When 256x256 PNG tiles exist on the SD card under /map/<z>/<x>/<y>
// — the Meshtastic UI layout — they are rendered centred on the current GPS
// location.

void map_screen_create();
void map_screen_show();
bool map_screen_is_active();
bool map_screen_guidance_active();
// UI task only. Pass false when either contact is lifted or cancelled.
bool map_screen_pinch(bool two,lv_point_t a,lv_point_t b);

// Open the GPS map centered on a selected destination with direct guidance.
// Used by Car Finder and saved waypoints.
void map_screen_focus(double lat, double lon);

// True only when /map exists on SD; the mesh screens use this to decide whether
// to insert the map screen into their swipe navigation.
bool map_screen_available();

void map_screen_show_gps();
bool map_screen_gps_back();
void map_screen_stop();

// Read-only offline map centered on the receiver location.
void map_screen_observation(double lat,double lon);

void map_screen_history(double lat,double lon);

// Return from manager without changing the original GPS/history navigation context.
void map_screen_manager_return(bool applied);

// Main task: true while the Maps caller context belongs to an add-on.
bool map_screen_addon_session();

// Transfer an existing suspended Maps session between its secondary screens.
void map_screen_secondary_rebind();
