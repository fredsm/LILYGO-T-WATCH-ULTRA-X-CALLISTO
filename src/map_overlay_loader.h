#pragma once
#include "map_overlay.h"
#include "map_scope.h"
#include <cstdint>
namespace maps {
constexpr unsigned overlay_point_budget=16384,overlay_line_budget=64,overlay_waypoint_budget=256;
struct OverlayFile {char path[scope_path_capacity];bool enabled,tiled;};
struct OverlayScene {
    // Includes hidden overlays, so the menu can restore them without a new scan.
    OverlayFile* choices=nullptr;
    unsigned choice_count=0;
    uint32_t serial=0,media=0;
    RoutePoint points[overlay_point_budget];
    GpxLine lines[overlay_line_budget];
    GpxWaypoint waypoints[overlay_waypoint_budget];
    unsigned count=0,line_count=0,waypoint_count=0,files=0,failed=0;
    bool truncated=false,temporary=false;
};
bool overlay_request(uint32_t generation,const Scope* history_selection=nullptr);
bool overlay_poll();
void overlay_cancel();
const OverlayScene* overlay_scene();
bool overlay_pending();
// UI-only persistent recovery switch. Does not modify collection settings,
// recordings, live tracking or the basemap tile index.
bool overlay_recovery_paused();
bool overlay_set_recovery_paused(bool paused);
// UI task. Draft order must match the currently published scene.
bool save_overlay_visibility(uint32_t serial,const bool* enabled,unsigned count);
}
