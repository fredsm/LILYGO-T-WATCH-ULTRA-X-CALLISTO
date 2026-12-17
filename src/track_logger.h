#pragma once
#include <stdint.h>
struct TrackStatus {
    bool recording=false,paused=false,busy=false;
    unsigned points=0,interval=5;
    uint32_t elapsed_ms=0;
    double distance_m=0,speed_kmph=0;
    const char* message="Idle";
};
TrackStatus track_logger_status();
bool track_logger_running();
void track_logger_start(unsigned interval);
void track_logger_pause();
void track_logger_stop();
void track_logger_recover();
void track_logger_tick();
