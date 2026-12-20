#include "gps_snapshot.h"
#include "gps_map_marker.h"
#include <cmath>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include <freertos/FreeRTOS.h>
#endif
namespace {
#ifdef TWATCH_SIMULATOR
std::mutex mux;
struct Guard{std::lock_guard<std::mutex> lock{mux};};
#else
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
struct Guard{Guard(){portENTER_CRITICAL(&mux);}~Guard(){portEXIT_CRITICAL(&mux);}};
#endif
uint32_t current=0;
bool active=false;
GpsSnapshot latest,last_known,map_last_known;
}
void gps_snapshot_session(uint32_t gen,bool enabled){
    Guard g;current=gen;active=enabled;latest=GpsSnapshot{};
}
bool gps_snapshot_publish(uint32_t gen,const GpsSnapshot& fix){
    Guard g;if(!active || gen!=current)return false;latest=fix;
    // Keep a separate last-known location across receiver power cycles. Never
    // change the live snapshot's generation/freshness semantics for other tools.
    if(fix.fresh(fix.fix_ms,1))last_known=fix;
    if(!fix.external&&gps_display::marker_sample(fix,fix.fix_ms))map_last_known=fix;
    return true;
}
GpsSnapshot gps_snapshot(){Guard g;return latest;}

GpsSnapshot gps_snapshot_last_known(){Guard g;return last_known;}
GpsSnapshot gps_snapshot_map_last_known(){Guard g;return map_last_known;}
