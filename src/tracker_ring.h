#pragma once
#include <stdint.h>
enum { TR_RING_FAIL=-1,TR_RING_NO_SOUND=0,TR_RING_APPLE=1,TR_RING_KEYFINDER=3 };
void tracker_ring_begin();
int tracker_ring_fire(const uint8_t address[6],uint8_t address_type);
int tracker_ring_run();
