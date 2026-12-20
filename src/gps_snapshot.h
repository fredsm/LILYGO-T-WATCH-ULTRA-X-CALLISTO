#pragma once
#include <stdint.h>
#include <cmath>
enum class GpsFixQuality : uint8_t { Unavailable, Stale, Weak, Usable, Good };
inline const char* gps_fix_quality_text(GpsFixQuality q){
    switch(q){case GpsFixQuality::Stale:return "Stale";case GpsFixQuality::Weak:return "Weak";case GpsFixQuality::Usable:return "Usable";case GpsFixQuality::Good:return "Good";default:return "Unavailable";}
}
struct GpsSnapshot {
    bool valid=false;
    double lat=0,lon=0;
    uint32_t fix_ms=0;
    uint32_t satellites=0;
    bool altitude_valid=false,speed_valid=false,course_valid=false;
    double altitude_m=0,speed_kmph=0,course_deg=0;
    bool receiver_fix_known=false, hdop_valid=false, accuracy_valid=false;
    uint8_t receiver_quality=0, fix_type=0;
    float hdop=0, accuracy_m=0;
    bool external=false;
    uint32_t external_max_age_ms=0;
    int64_t utc=0; // provider timestamp, never a watch RTC synchronization
    bool coordinates_valid() const {return std::isfinite(lat)&&std::isfinite(lon)&&std::fabs(lat)<=90&&std::fabs(lon)<=180;}
    bool fresh(uint32_t now,uint32_t max_age) const {return valid && coordinates_valid() && (!receiver_fix_known||receiver_quality!=0) && fix_type!=1 && uint32_t(now-fix_ms)<max_age&&(!external||uint32_t(now-fix_ms)<external_max_age_ms);}
    bool navigation_ready(uint32_t now) const {return external?fresh(now,external_max_age_ms)&&(accuracy_valid?accuracy_m>0&&accuracy_m<=100:satellites>=4&&hdop_valid&&hdop>0&&hdop<=5):fresh(now,5000)&&satellites>=4;}
    GpsFixQuality quality(uint32_t now,uint32_t max_age=5000) const {
        if(!valid||!coordinates_valid()||(receiver_fix_known&&!receiver_quality)||fix_type==1)return GpsFixQuality::Unavailable;
        if(!fresh(now,external?external_max_age_ms:max_age))return GpsFixQuality::Stale;
        if(external)return navigation_ready(now)?GpsFixQuality::Usable:GpsFixQuality::Weak;
        if(satellites<4||fix_type==2||(hdop_valid&&(!std::isfinite(hdop)||hdop<=0||hdop>5)))return GpsFixQuality::Weak;
        if(receiver_fix_known&&fix_type==3&&hdop_valid&&hdop<=2)return GpsFixQuality::Good;
        return GpsFixQuality::Usable;
    }
};
void gps_snapshot_session(uint32_t generation,bool enabled);
bool gps_snapshot_publish(uint32_t generation,const GpsSnapshot& fix);
GpsSnapshot gps_snapshot();

// Last valid location in this boot, even when the receiver is off. Not a live fix.
GpsSnapshot gps_snapshot_last_known();
// Separate internal Maps cache: never replace an accepted 3+ satellite
// location with a sub-three-satellite or explicit no-fix sample.
GpsSnapshot gps_snapshot_map_last_known();
