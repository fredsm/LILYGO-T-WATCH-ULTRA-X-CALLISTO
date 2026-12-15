#pragma once
#include "gps_snapshot.h"

// Only distinct, continuous good fixes can prove stationarity. Compare to
// a fixed anchor so slow movement cannot hide in small adjacent steps.
class GpsStationaryWindow {
    double lat=0,lon=0;
    uint32_t start=0,last=0;
    bool tracking=false;
public:
    static constexpr uint32_t duration=120000;
    void reset(){tracking=false;}
    uint32_t elapsed() const {return tracking?uint32_t(last-start):0;}
    bool sample(const GpsSnapshot& f,uint32_t now){
        if(f.quality(now)!=GpsFixQuality::Good || !f.speed_valid ||
           !std::isfinite(f.speed_kmph) || f.speed_kmph<0 || f.speed_kmph>1.5 ||
           (f.accuracy_valid && (!std::isfinite(f.accuracy_m) || f.accuracy_m<=0 || f.accuracy_m>15))){
            reset();return false;
        }
        if(tracking && f.fix_ms==last)return elapsed()>=duration;
        if(tracking && uint32_t(f.fix_ms-last)>=5000)reset();
        if(tracking){
            const double dy=(f.lat-lat)*111320.0;
            const double dx=std::remainder(f.lon-lon,360.0)*111320.0*std::cos(lat*0.0174532925199433);
            if(dx*dx+dy*dy>225.0)reset();
        }
        if(!tracking){lat=f.lat;lon=f.lon;start=f.fix_ms;tracking=true;}
        last=f.fix_ms;
        return elapsed()>=duration;
    }
};
