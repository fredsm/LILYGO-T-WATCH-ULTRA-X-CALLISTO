#include "cache_adapter.h"
#include "status_cache.h"
#include "gps_snapshot.h"
#include "power_manager.h"
#include "diagnostics_manager.h"
#include <cmath>

namespace twatch::sdk {
bool utc_seconds(const struct tm& t,int64_t& out) {
    out=0;
    int64_t y=int64_t(t.tm_year)+1900;
    int m=t.tm_mon+1,d=t.tm_mday;
    if(y<1970||y>9999||m<1||m>12||d<1||t.tm_hour<0||t.tm_hour>23||
       t.tm_min<0||t.tm_min>59||t.tm_sec<0||t.tm_sec>59) return false;
    constexpr int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    bool leap=y%4==0&&(y%100!=0||y%400==0);
    if(d>days[m-1]+(m==2&&leap?1:0)) return false;
    const auto prev=y-1;
    int64_t since=(y-1970)*365+prev/4-prev/100+prev/400-(1969/4-1969/100+1969/400);
    for(int i=1;i<m;++i) since+=days[i-1]+(i==2&&leap?1:0);
    out=(since+d-1)*86400+t.tm_hour*3600+t.tm_min*60+t.tm_sec;
    return true;
}
CachedSamples firmware_cached_samples(uint64_t now,uint32_t ms) {
    CachedSamples s{};
    const auto cache=status_cache_snapshot();
    const auto batt_age=uint32_t(ms-cache.battery_at);
    const bool battery=cache.battery_valid&&batt_age<=15000&&cache.battery_percent>=0&&cache.battery_percent<=100;
    s.power=true;
    s.power_value={now,battery?cache.battery_percent:-1,getCpuFrequency(),
        uint8_t(battery&&cache.charging),uint8_t(power_screen_off()),
        uint8_t(power_screen_locked()),uint8_t(power_is_asleep())};
    const auto clock_age=uint32_t(ms-cache.clock_at);
    int64_t epoch=0;
    if(cache.clock_valid&&clock_age<=60000&&uint64_t(clock_age)<=now&&utc_seconds(cache.utc,epoch)){
        s.time=true;s.time_value={now,epoch+clock_age/1000};
    }
    const auto fix=gps_snapshot();
    const auto fix_age=uint32_t(ms-fix.fix_ms);
    s.gps=true;s.gps_value.sample_ms=now;
    if(fix.valid&&fix_age<=15000&&uint64_t(fix_age)<=now&&std::isfinite(fix.lat)&&std::isfinite(fix.lon)&&
       fix.lat>=-90&&fix.lat<=90&&fix.lon>=-180&&fix.lon<=180){
        s.gps_value={now-fix_age,int32_t(std::llround(fix.lat*1e7)),int32_t(std::llround(fix.lon*1e7)),1};
    }
    const auto diag=diagnostics_snapshot();
    const auto diag_age=uint32_t(diag.uptime_ms-diag.memory_sample_ms);
    if(diag.ready&&diag.memory_sample_ms&&diag_age<=5000&&uint64_t(diag_age)<=now){
        s.diagnostics=true;
        s.diagnostics_value={now-diag_age,diag.heap,diag.min_heap,diag.largest,diag.psram,
            diag.max_ui_gap_ms,diag.stalls,{diag.core0,diag.core1}};
    }
    // No always-on accelerometer stream: an existing motion owner may publish
    // a sample later. Until then sensor service returns unavailable.
    return s;
}
}
