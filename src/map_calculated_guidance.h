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
    double next_maneuver_m=0; // geometric along-route distance, not straight line

};
// Cumulative distances are geometric; displayed distance and ETA are scaled
// to the engine's reported length/time, not assumed identical to geometry.
bool prepare_calculated_guidance(const CalculatedRoute&,float* cumulative);
bool update_calculated_guidance(CalculatedGuidance&,const CalculatedRoute&,const float* cumulative,map_geometry::Coordinate fix);
}
