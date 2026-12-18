#pragma once
#include <lvgl.h>

// Maps is opened from GPS Tools or a caller requesting a map view.
void map_screen_create();
bool map_screen_is_active();
bool map_screen_guidance_active();
// UI task only. Pass false when either contact is lifted or cancelled.
bool map_screen_pinch(bool two,lv_point_t a,lv_point_t b);

// Open the GPS map centered on a selected destination with direct guidance.
// Used by Car Finder and saved waypoints.
void map_screen_focus(double lat, double lon);

void map_screen_show_gps();
bool map_screen_gps_back();
void map_screen_stop();

// Read-only offline map centered on the receiver location.
void map_screen_observation(double lat,double lon);

void map_screen_history(double lat,double lon);

// Return from manager without changing the original GPS/history navigation context.
void map_screen_manager_return(bool applied,bool basemap_changed=true);

// Main task: true while the Maps caller context belongs to an add-on.
bool map_screen_addon_session();

// Transfer an existing suspended Maps session between its secondary screens.
void map_screen_secondary_rebind();
void map_screen_secondary_return_to_search();

bool map_screen_car_history_visible();
