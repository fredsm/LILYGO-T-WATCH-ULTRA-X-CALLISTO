// Retired automatic nearest-device operation; the cutoff branch preserves
// its implementation. A future explicit, owner-authorized target workflow
// can use the shared NimBLE connection manager.
#include "tracker_ring.h"
void tracker_ring_begin(){}
int tracker_ring_fire(const uint8_t[6],uint8_t){return TR_RING_FAIL;}
int tracker_ring_run(){return TR_RING_FAIL;}
