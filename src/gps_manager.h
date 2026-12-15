#pragma once
#include "gps_snapshot.h"
#include <stdint.h>

// UI/main-task ownership API. Each logical consumer holds at most one lease.
// Read immutable snapshots from any task; do not start/stop the UART there.
enum class GpsClient : uint8_t { Manual, Car, Map, Waypoints, Track, Mesh, Adsb, Survey, TimeSync, Weather, Count };
bool gps_manager_acquire(GpsClient client);
void gps_manager_release(GpsClient client);
void gps_manager_force_off();
bool gps_manager_powered();
bool gps_manager_has_owner(GpsClient client);
uint32_t gps_manager_owners();
const char* gps_manager_client_name(GpsClient client);
GpsSnapshot gps_manager_fix();
bool gps_manager_has_fix();

void gps_manager_pause_foreground();
void gps_manager_resume_foreground();

// Auto-mode retention; UI owner only. Zero disables cooldown.
void gps_manager_tick();
uint32_t gps_manager_cooldown_remaining();
uint32_t gps_manager_cooldown_setting();
bool gps_manager_set_cooldown(uint32_t ms);

// Optional offline M10 assistance, applied only on a new owned power session.
bool gps_manager_aiding_enabled();
bool gps_manager_set_aiding(bool enabled);
const char* gps_manager_aiding_status();
