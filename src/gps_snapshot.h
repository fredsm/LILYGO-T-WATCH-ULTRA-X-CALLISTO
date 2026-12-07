#pragma once
#include <stdint.h>
struct GpsSnapshot {
    bool valid=false;
    double lat=0,lon=0;
    uint32_t fix_ms=0;
    uint32_t satellites=0;
    bool altitude_valid=false,speed_valid=false,course_valid=false;
    double altitude_m=0,speed_kmph=0,course_deg=0;
    bool fresh(uint32_t now,uint32_t max_age) const {return valid && uint32_t(now-fix_ms)<max_age;}
};
void gps_snapshot_session(uint32_t generation,bool enabled);
bool gps_snapshot_publish(uint32_t generation,const GpsSnapshot& fix);
GpsSnapshot gps_snapshot();

// Last valid location in this boot, even when the receiver is off. Not a live fix.
GpsSnapshot gps_snapshot_last_known();
