#pragma once
#include <stdint.h>
#include "map_route.h"
#include "track_projection.h"
struct TrackStatus {
    bool recording=false,paused=false,busy=false;
    unsigned points=0,interval=5,persisted_points=0,unsaved_points=0;
    uint32_t elapsed_ms=0;
    double distance_m=0,speed_kmph=0;
    const char* message="Idle";
};
// UI task only. Borrowed view valid until the next recorder mutation; never retain
// the pointer in a worker or an LVGL draw descriptor.
struct TrackLiveView {
    const maps::RoutePoint* points=nullptr;
    unsigned count=0;
    uint32_t revision=0;
    bool active=false;
    const maps::TrackProjected* projected=nullptr;
    const maps::TrackBounds* bounds=nullptr;
};
TrackLiveView track_logger_live_view();
TrackStatus track_logger_status();
bool track_logger_running();
void track_logger_start(unsigned interval);
void track_logger_pause();
void track_logger_stop();
void track_logger_recover();
void track_logger_tick();
