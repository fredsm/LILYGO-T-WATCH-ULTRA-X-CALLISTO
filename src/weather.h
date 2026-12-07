#pragma once
#include <stdint.h>
#include <stddef.h>

constexpr unsigned WEATHER_DAYS=4; // today plus the next three calendar days
struct WeatherDay {
    float high_c=0,low_c=0,rain_mm=0,gust_kmh=0;
    int16_t code=0,precip_pct=0;
};
struct WeatherSample {
    bool valid=false;
    float temp_c=0;
    int humidity_pct=0,pressure_hpa=0;
    uint32_t age_ms=0;
    bool age_known=false,forecast_valid=false;
    int32_t first_day=0,utc_offset=0; // local calendar day since Unix epoch
    int today_index=-1;
    WeatherDay days[WEATHER_DAYS]{};
};
// Shared, allocation-free parsing and compact forecast insights. No hourly data.
bool weather_parse_response(const char* json,WeatherSample& out);
void weather_set_age(WeatherSample& sample,uint32_t saved_epoch,uint32_t now_epoch,
                     uint32_t elapsed_ms,bool same_boot);
// Compact home reading; daily low/high and max precipitation probability.
void weather_format_conditions(const WeatherSample& sample,char* out,size_t capacity);
void weather_format_insight(const WeatherSample& sample,char* out,size_t capacity);
void weather_format_reading_age(const WeatherSample& sample,char* out,size_t capacity);
// Short GPS acquisition status; empty when no acquisition is underway/recent.
const char* weather_gps_status_text();
void weather_init();
void weather_bg_tick();
bool weather_fetch_async(); // manual only; may acquire a bounded GPS lease
bool weather_is_fetching();
WeatherSample weather_get();
const char* weather_last_status_text();
