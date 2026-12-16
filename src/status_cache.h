#pragma once
#include <time.h>
#include <stdint.h>
// RTC/PMU have one hardware owner (UI). Consumers
// read cached values instead of each performing their own I2C transaction.
void status_cache_sample_clock(); // force read after clock changes
void status_cache_poll_clock();   // periodic refresh; cache advances between reads
bool status_cache_sample_battery(bool* external_power=nullptr);
void status_cache_clock(struct tm* utc);
int status_cache_battery_percent();
bool status_cache_charging();

// Cache-only snapshot. Never starts I2C, even before the first valid sample.
// Timestamps are millis() at sample time; the caller handles wrap and age.
struct StatusCacheSnapshot {
    struct tm utc{};
    uint32_t clock_at=0, battery_at=0;
    int battery_percent=-1;
    bool clock_valid=false, battery_valid=false, charging=false;
};
StatusCacheSnapshot status_cache_snapshot();
