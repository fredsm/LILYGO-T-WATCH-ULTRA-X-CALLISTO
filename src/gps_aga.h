#pragma once
#include "map_auth.h"
#include <stdint.h>
namespace gps_aga {
struct Config {
    uint8_t version=1, enabled=0, automatic=0;
    char url[241]{};
    maps::MapAuth auth;
};
Config config();
// Cached UI-task result of reading the committed configuration.
bool settings_ready();
// Nonsecret configuration validation. nullptr means valid.
const char* configuration_error(const Config&);
bool save(const Config&);
const char* save_status();
bool refresh();
void cancel();
void stop_injection();
bool uart_busy();
void session_end();
// Called only from GPS manager on the UI task. Does not acquire GPS.
void tick(uint32_t now,uint32_t receiver_started,bool owned,bool ready,bool fixed,bool saving);
struct Stats {
    const char* status="Disabled";const char* injection="Not attempted";
    unsigned accepted=0,rejected=0,unconfirmed=0,retained=0,cache_bytes=0,today_frames=0;
    int requests_today=-1;bool busy=false;
};
Stats stats();
}
