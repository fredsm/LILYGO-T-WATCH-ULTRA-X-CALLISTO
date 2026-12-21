#pragma once
namespace maps {struct Scope;}

// Save the current GPS fix as your parking spot. The saved-location view
// needs no Car GPS lease; Find Car explicitly starts arrow + distance guidance
// (GPS course while moving, north-up while stationary). Back ends Find/Update
// and returns to the saved view before leaving the tool. The saved spot also
// shows as a marker on the map.
void car_screen_show();
bool car_screen_is_active();
bool car_screen_guidance_active();

void car_screen_stop();

bool car_screen_back();
bool car_screen_history_visible();
// UI-only return from a temporary history map; copies selection before unload.
void car_screen_history_return(const maps::Scope& selection);
