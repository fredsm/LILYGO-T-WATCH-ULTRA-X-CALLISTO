#pragma once
#include "waypoint_groups.h"
#include "map_scope.h"
// UI task only; existing Vault-aware dataset. No GPS lease is acquired.
vault::Result gps_waypoints_read(GpsWaypoint (&points)[gps_waypoint_limit],unsigned& count);
vault::Result gps_waypoints_save_at(const char* name,double lat,double lon);
uint32_t gps_waypoints_revision();
void gps_navigation_screen_create();
void gps_waypoints_show();
void gps_track_show();
bool gps_navigation_screen_is_active();
bool gps_navigation_history_back();
void gps_navigation_history_return(bool tracking,const maps::Scope& selection);
void gps_navigation_screen_stop();

void gps_track_start();
void gps_track_stop();
// UI task only; does not load a screen, wake or unlock the watch.
void gps_track_reminder_tick();
bool gps_track_reminder_visible();
bool gps_track_reminder_cancel();
