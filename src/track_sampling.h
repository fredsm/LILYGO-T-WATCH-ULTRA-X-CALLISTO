#pragma once
#include "gps_snapshot.h"
#include <cstdint>

// UI-task sampler. A fix is eligible at observation time, not at the later
// sampling deadline. Never replay a fix merely because a timer expired.
struct TrackSampler {
    GpsSnapshot candidate{};
    int64_t utc=0;
    uint32_t last_sample=0,observed_ms=0;
    bool available=false,observed=false,split=true,source=false,new_observation=false,has_record=false,terminal_available=false;
    double recorded_lat=0,recorded_lon=0;
    static constexpr uint32_t gap_ms=15000;
    void begin(uint32_t now,uint32_t interval){*this=TrackSampler{};last_sample=now-interval;}
    void discontinuity(){available=terminal_available=false;split=true;}
    void offer(const GpsSnapshot& fix,uint32_t now,int64_t wall_utc){
        new_observation=false;
        // External source authorization and freshness must remain current.
        if(!fix.navigation_ready(now)){if(candidate.external)available=terminal_available=false;return;}
        if(observed&&source!=fix.external){discontinuity();observed=false;}
        if(observed&&observed_ms==fix.fix_ms&&source==fix.external)return;
        if(observed&&uint32_t(fix.fix_ms-observed_ms)>=gap_ms)split=true;
        observed=true;observed_ms=fix.fix_ms;source=fix.external;
        candidate=fix;utc=fix.external?fix.utc:wall_utc-uint32_t(now-fix.fix_ms)/1000;
        available=terminal_available=true;new_observation=true;
    }
    bool due(uint32_t now,uint32_t interval)const{return available&&uint32_t(now-last_sample)>=interval&&
        (new_observation||!has_record||split||candidate.lat!=recorded_lat||candidate.lon!=recorded_lon);}
    // A filtered observation consumes this sampling opportunity, without
    // moving the stored anchor or replaying it at the next UI tick.
    void skipped(uint32_t now){available=false;new_observation=false;last_sample=now;}
    // An eligible but movement-filtered observation remains a possible
    // final endpoint. A recorded observation must never be written twice.
    bool terminal_ready()const{return terminal_available;}
    void recorded(uint32_t now){recorded_lat=candidate.lat;recorded_lon=candidate.lon;has_record=true;split=false;terminal_available=false;skipped(now);}
};
