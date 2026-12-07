#undef NDEBUG
#include "../../src/weather.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <string>

static const char* json=R"({"utc_offset_seconds":-18000,"current_units":{"temperature_2m":"°C"},"current":{"temperature_2m":10.5,"relative_humidity_2m":65,"surface_pressure":1013.4},"daily":{"time":["2026-12-05","2026-12-06","2026-12-07","2026-12-08"],"temperature_2m_max":[15,12,11,10],"temperature_2m_min":[5,3,4,2],"rain_sum":[0,4,0,0],"showers_sum":[0,1,0,0],"precipitation_probability_max":[0,85,0,0],"wind_gusts_10m_max":[15,20,21,25],"weather_code":[0,63,0,0]}})";
static void insight(const WeatherSample& w,const char* expected){char s[64];weather_format_insight(w,s,sizeof(s));assert(!strcmp(s,expected));}
static void reading(const WeatherSample& w,const char* expected){char s[64];weather_format_reading_age(w,s,sizeof(s));assert(!strcmp(s,expected));}
static void conditions(const WeatherSample& w,const char* expected){char s[64];weather_format_conditions(w,s,sizeof(s));assert(!strcmp(s,expected));}
int main(){
    WeatherSample w;
    assert(weather_parse_response(json,w)&&w.valid&&w.forecast_valid&&w.temp_c==10.5&&w.humidity_pct==65&&w.pressure_hpa==1013);
    assert(w.days[1].rain_mm==5&&w.days[1].precip_pct==85);
    uint32_t at=uint32_t(int64_t(w.first_day)*86400-w.utc_offset+36000);
    weather_set_age(w,at,at+600,0,false);
    assert(w.age_known&&w.age_ms==600000&&w.today_index==0);
    reading(w,"Read: 10 mins ago");
    weather_set_age(w,at,at+30,0,false);reading(w,"Read: just now");
    weather_set_age(w,at,at+60,0,false);reading(w,"Read: 1 min ago");
    weather_set_age(w,at,at+4*3600,0,false);reading(w,"Read: 4 hours ago");
    weather_set_age(w,at,at+600,0,false);
    conditions(w,"10C (5C/15C) H 65% 1013hPa P 0%");
    insight(w,"Rain likely tomorrow");
    w.days[3].code=95;insight(w,"Storms possible in 3 days");
    w.days[3].code=0;w.days[2].gust_kmh=70;insight(w,"Strong wind gusts in 2 days");
    w.days[2].gust_kmh=20;w.days[3].low_c=-1;insight(w,"Freeze possible in 3 days");
    w.days[3].low_c=2;w.days[2].high_c=36;insight(w,"High heat possible in 2 days");w.days[2].high_c=11;w.days[1].rain_mm=0;w.days[1].precip_pct=0;insight(w,"Colder over next 3 days");
    w.days[1].high_c=21;w.days[2].high_c=22;w.days[3].high_c=24;insight(w,"Warmer over next 3 days");
    w.days[1].high_c=21;w.days[2].high_c=15;w.days[3].high_c=15;insight(w,"Warmer tomorrow by 6C");
    // Crossing midnight must not keep yesterday's "tomorrow" label.
    weather_set_age(w,at,at+18*3600,0,false);assert(w.today_index==1);conditions(w,"10C (3C/21C) H 65% 1013hPa P 0%");insight(w,"Colder over next 2 days");
    weather_set_age(w,at,at+86400,0,false);conditions(w,"10C (--/--) H 65% 1013hPa P --");insight(w,"Refresh for fresh outlook");
    weather_set_age(w,at,0,0,false);assert(!w.age_known);reading(w,"Read: age unknown");insight(w,"Refresh for fresh outlook");
    assert(!weather_parse_response("{\"current\":{\"temperature_2m\":null}}",w)&&!w.valid);
    std::string partial=json;auto pos=partial.find("[0,85,0,0]");partial.replace(pos,10,"[0,null,0,0]");
    assert(weather_parse_response(partial.c_str(),w)&&w.valid&&!w.forecast_valid);
    conditions(w,"10C (--/--) H 65% 1013hPa P --");
    conditions(WeatherSample{},"weather -");reading(WeatherSample{},"Read: --");
    puts("Weather forecast, hazard priority, trends, calendar rollover, cache and invalid data passed");
}
