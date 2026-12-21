#pragma once
#include "map_overlay.h"
#include "map_scope.h"
#include <cstdint>
namespace maps {
constexpr unsigned overlay_point_budget=16384,overlay_line_budget=64,overlay_waypoint_budget=256;
struct OverlayScene {
    RoutePoint points[overlay_point_budget];
    GpxLine lines[overlay_line_budget];
    GpxWaypoint waypoints[overlay_waypoint_budget];
    TrackGeometry tracks[overlay_line_budget]{};
    map_geometry::FitBounds track_bounds{};
    unsigned count=0,line_count=0,waypoint_count=0,files=0,failed=0;
    bool truncated=false,temporary=false,sampled=false;
};
bool overlay_request(uint32_t generation,const Scope* history_selection=nullptr,bool sample_saved=true);
bool overlay_poll();
void overlay_cancel();
// UI-only: hide saved display samples without discarding route metadata or
// scheduling another SD read. A later enable can rebuild the scene.
void overlay_drop_track_samples();
const OverlayScene* overlay_scene();
uint32_t overlay_scene_revision(); // UI only; changes on publication or release
bool overlay_pending();
// UI-only persistent recovery switch. Does not modify collection settings,
// recordings, live tracking or the basemap tile index.
bool overlay_recovery_paused();
bool overlay_set_recovery_paused(bool paused);
}
