#ifdef NDEBUG
#undef NDEBUG
#endif
#include "cache_adapter.h"
#include "status_cache.h"
#include "gps_snapshot.h"
#include "power_manager.h"
#include "diagnostics_manager.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace twatch::sdk;
static StatusCacheSnapshot cache{};static GpsSnapshot gps{};static DiagSnapshot diag{};
StatusCacheSnapshot status_cache_snapshot(){return cache;}
GpsSnapshot gps_snapshot(){return gps;}
DiagSnapshot diagnostics_snapshot(){return diag;}
uint32_t getCpuFrequency(){return 160;}
bool power_screen_off(){return false;}
bool power_screen_locked(){return false;}
bool power_is_asleep(){return false;}
int main(){
    struct tm t{};t.tm_year=70;t.tm_mday=1;int64_t epoch=-1;
    assert(utc_seconds(t,epoch)&&epoch==0);
    t.tm_year=100;t.tm_mon=1;t.tm_mday=29;
    assert(utc_seconds(t,epoch)&&epoch==951782400);
    t.tm_year=200;assert(!utc_seconds(t,epoch)); // 2100 not a leap year
    auto s=firmware_cached_samples(100,100);
    assert(s.power&&s.power_value.battery_percent==-1&&!s.time&&s.gps&&!s.gps_value.valid_fix&&!s.diagnostics&&!s.sensors);
    cache.utc={};cache.utc.tm_year=70;cache.utc.tm_mday=1;
    cache.clock_at=1000;cache.clock_valid=true;cache.battery_at=1000;cache.battery_valid=true;cache.battery_percent=77;cache.charging=true;
    gps={true,35.2,-80.5,1500};
    diag.ready=true;diag.uptime_ms=2000;diag.memory_sample_ms=1000;
    diag.heap=10000;diag.min_heap=9000;diag.largest=8000;diag.core0=-1;diag.core1=50;
    s=firmware_cached_samples(2000,2000);
    assert(s.time&&s.time_value.utc_seconds==1&&s.power_value.battery_percent==77&&s.power_value.charging);
    assert(s.gps_value.valid_fix&&s.gps_value.latitude_e7==352000000&&s.gps_value.longitude_e7==-805000000);
    assert(s.diagnostics&&s.diagnostics_value.core_load[0]==-1&&s.diagnostics_value.sample_ms==1000);
    gps.lat=std::numeric_limits<double>::quiet_NaN();s=firmware_cached_samples(2000,2000);assert(!s.gps_value.valid_fix);
    diag.uptime_ms=70000;s=firmware_cached_samples(70000,70000);
    assert(!s.time&&!s.diagnostics&&!s.gps_value.valid_fix&&s.power_value.battery_percent==-1);
    cache.battery_at=UINT32_MAX-999;cache.clock_at=UINT32_MAX-999;
    s=firmware_cached_samples(uint64_t(UINT32_MAX)+1001,1000);
    assert(s.time&&s.time_value.utc_seconds==2&&s.power_value.battery_percent==77);
    std::puts("Cache adapter: invalid/stale samples, UTC leap dates and millis wrap passed");
}
