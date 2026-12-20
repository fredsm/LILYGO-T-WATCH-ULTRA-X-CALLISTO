#pragma once
#include <stdint.h>
namespace gps_dbd {
// UI-owned state machine. Does not own GPS power or a task.
void tick(uint32_t now,uint32_t receiver_started,bool owned,bool ready,bool fixed,bool live_fix,bool quiet);
void end();
bool enabled();
bool set_enabled(bool);
bool busy();
bool wire_busy();
const char* status();
struct Stats {int age_seconds=-1;unsigned expected=0,accepted=0,captured=0;};
Stats stats();
}

#ifdef TWATCH_SIMULATOR
#include "gps_dbd_protocol.h"
namespace gps_dbd {
// Synthetic receiver snapshots, real inline storage worker and Vault crypto.
// Only use with the simulator's synchronous storage backend.
bool sim_store(const Blob& sample);
bool sim_load(const gps_orbit::Identity& id,uint32_t utc,Blob& out);
}
#endif
