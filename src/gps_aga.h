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
bool save(const Config&);
bool refresh();
void cancel();
void stop_injection();
bool uart_busy();
void session_end();
// Called only from GPS manager on the UI task. Does not acquire GPS.
void tick(uint32_t now,bool owned,bool ready,bool fixed,bool saving);
struct Stats {const char* status="Disabled";const char* injection="Not attempted";unsigned accepted=0,rejected=0;bool busy=false;};
Stats stats();
}
