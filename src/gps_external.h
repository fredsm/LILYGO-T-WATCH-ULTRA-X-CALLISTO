#pragma once
#include "gps_external_protocol.h"
#include "map_auth.h"
namespace gps_external {
struct Config {
    uint8_t version=1;
    Mode mode=Mode::Internal;
    Format format=Format::Json;
    uint8_t assist=0,interval_s=5,timeout_s=3,max_age_s=30;
    char url[241]{};
    maps::MapAuth auth;
};
bool valid_config(const Config&);
Config config();
bool settings_ready();
bool save(const Config&);
Mode mode();
bool assist_enabled();
GpsSnapshot snapshot();
// UI only: test uses the committed endpoint, never publishes a navigation fix.
bool test();
void cancel();
void stop_demand();
void set_editing(bool active);
void tick(uint32_t now,bool demand,bool allowed,bool saving);
struct Stats {const char* status="Internal GPS";uint32_t polls=0,accepted=0,failures=0,age_ms=UINT32_MAX;bool busy=false;};
Stats stats();
#ifdef TWATCH_SIMULATOR
bool sim_publish(const char* data,size_t size,int64_t utc,uint32_t now);
#endif
}
