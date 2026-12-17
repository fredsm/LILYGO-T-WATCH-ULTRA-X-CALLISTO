#undef NDEBUG
#include "../../src/weather.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <string>

static const char* json=R"({"utc_offset_seconds":-18000,"current_units":{"temperature_2m":"°C"},"current":{"temperature_2m":10.5,"relative_humidity_2m":65,"surface_pressure":1013.4},"daily":{"time":["2026-12-05","2026-12-06","2026-12-07","2026-12-08"],"temperature_2m_max":[15,12,11,10],"temperature_2m_min":[5,3,4,2],"rain_sum":[0,4,0,0],"showers_sum":[0,1,0,0],"precipitation_probability_max":[0,85,0,0],"wind_gusts_10m_max":[15,20,21,25],"weather_code":[0,63,0,0]}})";
static void insight(const WeatherSample& w,const char* expected){char s[64];weather_format_insight(w,s,sizeof(s));if(strcmp(s,expected))fprintf(stderr,"Expected '%s', got '%s'\n",expected,s);assert(!strcmp(s,expected));assert(strlen(s)<=44);}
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
    insight(w,"Nice today | Rain (+1) | Cold night (+2)");
    w.days[3].code=95;insight(w,"Nice today | Rain (+1) | Cold night (+2)"); // fourth day excluded
    w.days[2].gust_kmh=70;insight(w,"Nice today | Rain (+1) | Strong wind (+2)");
    // Independent scenarios based on real daily fields, not fixed phrases.
    auto baseline=w;for(auto& d:baseline.days){d=WeatherDay{};d.high_c=20;d.low_c=10;}
    auto v=baseline;insight(v,"Nice all 3 days");
    v.days[0].low_c=3;insight(v,"Cold tonight | Milder nights next 2 days");
    v=baseline;v.days[0].low_c=-1;v.days[1].low_c=0;v.days[2].code=73;insight(v,"Freeze today & tomorrow | Snow (+2)");
    v=baseline;v.days[1].rain_mm=4;v.days[1].precip_pct=85;v.days[2]=v.days[1];insight(v,"Nice today | Rain next 2 days");
    v.days[0]=v.days[1];insight(v,"Rain all 3 days");
    v.days[2].precip_pct=45;insight(v,"Rain chance all 3 days");
    v=baseline;v.days[0].gust_kmh=75;v.days[1].gust_kmh=66;v.days[2].high_c=31;insight(v,"Strong wind today & tomorrow | Hot (+2)");
    v=baseline;v.days[0].high_c=12;v.days[1].high_c=18;v.days[2].high_c=24;insight(v,"Nice today | Warmer next 2 days");
    v.days[2].high_c=18;insight(v,"Nice today | Warmer next 2 days");
    v=baseline;v.days[1].high_c=25;v.days[2].high_c=18;insight(v,"Nice today | Warmer (+1) | Colder (+2)");
    v=baseline;v.days[0].code=95;v.days[1].code=66;v.days[2].code=85;insight(v,"Storms today | Ice (+1) | Snow (+2)");
    // A narrow layout retains severe events ahead of lower-priority comfort.
    v=baseline;v.days[2].code=73;char narrow[14]{};weather_format_insight(v,narrow,sizeof(narrow));assert(!strcmp(narrow,"Snow (+2)"));
    // Crossing midnight must not keep yesterday's "tomorrow" label.
    w=baseline;w.days[3].code=73;weather_set_age(w,at,at+18*3600,0,false);assert(w.today_index==1);conditions(w,"10C (10C/20C) H 65% 1013hPa P 0%");insight(w,"Nice today & tomorrow | Snow (+2)");
    weather_set_age(w,at,at+86400,0,false);conditions(w,"10C (--/--) H 65% 1013hPa P --");insight(w,"Refresh for fresh outlook");
    weather_set_age(w,at,0,0,false);assert(!w.age_known);reading(w,"Read: age unknown");insight(w,"Refresh for fresh outlook");
    assert(!weather_parse_response("{\"current\":{\"temperature_2m\":null}}",w)&&!w.valid);
    std::string partial=json;auto pos=partial.find("[0,85,0,0]");partial.replace(pos,10,"[0,null,0,0]");
    assert(weather_parse_response(partial.c_str(),w)&&w.valid&&!w.forecast_valid);
    conditions(w,"10C (--/--) H 65% 1013hPa P --");
    conditions(WeatherSample{},"weather -");reading(WeatherSample{},"Read: --");
    puts("Weather forecast, hazard priority, trends, calendar rollover, cache and invalid data passed");
}
