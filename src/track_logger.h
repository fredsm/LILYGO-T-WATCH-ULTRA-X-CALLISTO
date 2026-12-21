#pragma once
#include <stdint.h>
#include "map_route.h"
#include "track_projection.h"
constexpr unsigned track_recording_part_points=8000;
struct TrackStatus {
    bool recording=false,paused=false,busy=false,recovery_required=false;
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
    const uint32_t* utc=nullptr; // aligned with points; zero = unknown, null = optional allocation unavailable
};
TrackLiveView track_logger_live_view();
TrackStatus track_logger_status();
bool track_logger_running();
// Read-only journal existence check, called ONLY in a Storage Manager job.
// An inconclusive read is not evidence that a journal is absent.
enum class TrackRecoveryCheck : uint8_t { Unknown, Clear, Required, Unavailable };
TrackRecoveryCheck track_logger_probe_recovery();
// UI task only. One pending reminder per continuous stationary episode.
bool track_logger_stationary_reminder_pending();
void track_logger_dismiss_stationary_reminder();
// The automatic Stop uses the normal asynchronous recorder pipeline. Do
// not claim success until it has acknowledged finalization.
enum class TrackAutoStopNotice : uint8_t { None, Finalizing, Saved, RecoveryRequired };
TrackAutoStopNotice track_logger_auto_stop_notice();
void track_logger_dismiss_auto_stop_notice();
void track_logger_start(unsigned interval);
void track_logger_pause();
void track_logger_stop();
void track_logger_recover();
void track_logger_tick();
