#pragma once
#include "gps_history_policy.h"
// UI/main task only. Never called by the UART worker.
const GpsHistoryData& gps_history_data();
bool gps_history_set_enabled(bool enabled);
bool gps_history_clear();
void gps_history_begin();
void gps_history_tick(bool shutdown=false);
const char* gps_history_status();
bool gps_history_last(GpsHistoryRecord& out);
