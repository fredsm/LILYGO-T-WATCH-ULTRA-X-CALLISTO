#pragma once
#include "gps_snapshot.h"
#include <stdint.h>

// UI/main-task ownership API. Each logical consumer holds at most one lease.
// Read immutable snapshots from any task; do not start/stop the UART there.
enum class GpsClient : uint8_t { Manual, Car, Map, Waypoints, Track, Mesh, Adsb, Survey, TimeSync, Weather, Status, Count };
bool gps_manager_acquire(GpsClient client);
void gps_manager_release(GpsClient client);
void gps_manager_force_off();
bool gps_manager_powered();
bool gps_manager_unclaimed();
bool gps_manager_has_owner(GpsClient client);
uint32_t gps_manager_owners();
const char* gps_manager_client_name(GpsClient client);
GpsSnapshot gps_manager_fix();
GpsSnapshot gps_manager_internal_fix();
bool gps_manager_location_active();
bool gps_manager_internal_has_fix();
bool gps_manager_has_fix();

void gps_manager_pause_foreground();
void gps_manager_resume_foreground();

// Auto-mode retention; UI owner only. Zero disables cooldown.
void gps_manager_tick();
// UI policy. A suspended manual claim retains the saved radio mode.
struct GpsPowerStats {
    const char* state="Off";
    uint32_t stationary_ms=0, suspensions=0, restores=0, last_fix_ms=0;
    bool suspended=false, map_wait=false, measured=false, session_ready=false;
};
void gps_manager_smart_idle(bool saving);
GpsPowerStats gps_manager_power_stats();
uint32_t gps_manager_cooldown_remaining();
uint32_t gps_manager_cooldown_setting();
bool gps_manager_set_cooldown(uint32_t ms);

// Optional offline M10 assistance, applied only on a new owned power session.
bool gps_manager_aiding_enabled();
bool gps_manager_set_aiding(bool enabled);
const char* gps_manager_aiding_status();
struct GpsAidStats {
    const char* time="Not attempted";
    const char* position="Not attempted";
    int position_age_seconds=-1;
    uint32_t position_error_cm=0;
    uint16_t time_error_seconds=0;
};
GpsAidStats gps_manager_aid_stats();
const char* gps_manager_receiver_status();
// AssistNow Autonomous uses the receiver's own broadcast orbit data.
bool gps_manager_orbit_enabled();
bool gps_manager_set_orbit(bool enabled);
const char* gps_manager_orbit_status();
struct GpsOrbitStats {
    const char* activity="Unknown";
    int usable=-1,before=-1,matched=-1,startup=-1;
    const char* identity="Unverified";
    bool prior_from_boot=false,prior_saved=false;
    bool waiting=false;
};
GpsOrbitStats gps_manager_orbit_stats();
