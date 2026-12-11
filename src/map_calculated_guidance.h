#pragma once
#include "map_routing.h"
#include "map_guidance.h"
namespace maps {
// UI-owned view of a calculated route. The caller owns the route and distances.
struct CalculatedGuidance {
    Guidance guidance{};
    double remaining_m=0;
    uint32_t remaining_s=0;
    int next_maneuver=-1;
    uint32_t deviation_since=0,last_fix_ms=0;
    bool deviation_tracking=false,recalculate_available=false;
    double next_maneuver_m=0; // geometric along-route distance, not straight line

};
// Cumulative distances are geometric; displayed distance and ETA are scaled
// to the engine's reported length/time, not assumed identical to geometry.
constexpr double recalculate_threshold_m=50.0;
constexpr uint32_t recalculate_sustain_ms=10000;
constexpr uint32_t auto_recalculate_cooldown_ms=60000;
// One attempt per cooldown, including rejected submissions. Keep this
// separate from route progress so successful replacement cannot reset it.
struct AutoRecalculateGate {
    bool attempted=false;
    uint32_t last_attempt=0;
    bool ready(uint32_t now) const {return !attempted||uint32_t(now-last_attempt)>=auto_recalculate_cooldown_ms;}
    void record(uint32_t now){attempted=true;last_attempt=now;}
};
bool auto_recalculate_eligible(const CalculatedGuidance&,const AutoRecalculateGate&,uint32_t now,bool enabled,bool native,bool fresh,bool busy);
// Distinct GPS fixes only. Gaps over 5 seconds restart the qualification.
void update_recalculate_offer(CalculatedGuidance&,uint32_t fix_ms,bool fresh);
bool prepare_calculated_guidance(const CalculatedRoute&,float* cumulative);
bool update_calculated_guidance(CalculatedGuidance&,const CalculatedRoute&,const float* cumulative,map_geometry::Coordinate fix);
}
