#pragma once
#include "transport.h"
#include <stdint.h>
#include <ctime>
namespace twatch::sdk {
// UI owner only; no sensor/RTC reads or new polling.
CachedSamples firmware_cached_samples(uint64_t now, uint32_t millis_now);
// Pure UTC conversion avoids local timezone/DST/32-bit time_t.
bool utc_seconds(const struct tm&,int64_t&);
}
