#pragma once
#include "map_routing.h"
namespace maps {
// Geometry-only guidance, generated in-place for a continuous native route.
// No road names, junction metadata, roundabout or lane inference.
// Bounded work and memory; cancellation clears the maneuver list.
bool generate_native_maneuvers(CalculatedRoute&,RoutingCancel=nullptr,void* context=nullptr);
}
