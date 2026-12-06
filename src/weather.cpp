#include "task_policy.h"
#include "memory_manager.h"
#include "weather.h"
#include "radio_manager.h"
#include "event_manager.h"
#include "wifi_manager.h"
#include "gps_manager.h"
#include "network_access.h"
#include <Arduino.h>
#include "tls_policy.h"
#include <esp_timer.h>
#include <Preferences.h>
#include <new>
#include <ctime>
#include <cmath>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
WeatherSample s_sample{};
uint32_t saved_at=0,saved_epoch=0,gps_started=0;
bool same_boot=false,fetching=false,waiting_gps=false;
const char* status="Tap to refresh";
char http_status[24];
constexpr const char* host="api.open-meteo.com";
constexpr uint32_t gps_timeout_ms=60000;
struct __attribute__((packed)) LegacyBlob {
    uint32_t magic,saved_epoch; float temp_c;
    int16_t humidity_pct,pressure_hpa;uint8_t valid,reserved[3];
};
// Fixed version marker; the previous current-only cache remains readable.
struct WeatherBlob {
    uint32_t magic=0x57570002,saved_epoch=0;
    WeatherSample sample{};
};
uint32_t epoch_now(){
    const time_t now=time(nullptr);return now>=1600000000L&&uint64_t(now)<=UINT32_MAX?uint32_t(now):0;
}
void persist(const WeatherSample& sample,uint32_t epoch){
    Preferences p;if(!p.begin("weather",false))return;
    WeatherBlob b{};b.saved_epoch=epoch;b.sample=sample;
    p.putBytes("sample",&b,sizeof(b));p.end();
}
enum Status {Connecting, Requesting, WifiDisabled, WifiBusy, NoCredentials, WifiTimeout, InternetOff, HttpError, TlsHttpError, TlsUnavailable, ParseError, Success};
void post(Status s,bool done){
    UiEvent e;e.kind=UiEventKind::Weather;e.weather.status=s;e.weather.done=done;event_publish(e);
}
struct Point {double lat,lon;};
// Verified HTTPS, bounded PSRAM response, no redirects or insecure fallback.
Status fetch_verified(const char* url,UiEvent& e){
    esp_http_client_config_t cfg{};
    cfg.url=url;cfg.timeout_ms=5000;cfg.buffer_size=1024;
    if(!tls_configure_verified(cfg))return TlsUnavailable;
    auto client=esp_http_client_init(&cfg);
    if(!client)return HttpError;
    struct ClientEnd{esp_http_client_handle_t h;~ClientEnd(){esp_http_client_cleanup(h);}} client_end{client};
    constexpr size_t cap=8193;
    char* body=static_cast<char*>(tw_memory::allocate(MemoryOwner::Weather,cap));
    if(!body)return ParseError;
    struct BufferEnd{char* p;~BufferEnd(){tw_memory::release(MemoryOwner::Weather,p,8193);}} body_end{body};
    esp_http_client_set_header(client,"Accept-Encoding","identity");
    const int64_t deadline=esp_timer_get_time()+20000000;
    if(esp_http_client_open(client,0)!=ESP_OK){e.value=-1;return TlsHttpError;}
    auto length=esp_http_client_fetch_headers(client);
    const auto code=esp_http_client_get_status_code(client);
    e.value=code;
    if(code!=200)return HttpError;
    bool chunked=esp_http_client_is_chunked_response(client);
    if(length>8192||length<0||(!chunked&&length==0))return ParseError;
    size_t used=0;
    while(chunked||used<size_t(length)){
        if(!network_access_enabled())return InternetOff;
        if(!radio_mode_allows(RadioKind::Wifi)||radio_manager_stats().suspended)return WifiDisabled;
        if(esp_timer_get_time()>=deadline)return HttpError;
        const size_t room=cap-used;
        const int n=esp_http_client_read(client,body+used,int(room<1024?room:1024));
        if(n<=0){if(n==0&&esp_http_client_is_complete_data_received(client))break;return HttpError;}
        used+=size_t(n);if(used>=cap)return ParseError;
    }
    if(!used||!esp_http_client_is_complete_data_received(client)||(!chunked&&used!=size_t(length)))return ParseError;
    if(!network_access_enabled())return InternetOff;
    if(!radio_mode_allows(RadioKind::Wifi)||radio_manager_stats().suspended)return WifiDisabled;
    body[used]=0;
    return weather_parse_response(body,e.weather.sample)?Success:ParseError;
}
void fetch_task(void* data){
    tw_memory::stack_enter(MemoryOwner::Weather,8192);
    Point point=*static_cast<Point*>(data);delete static_cast<Point*>(data);
    UiEvent e;e.kind=UiEventKind::Weather;e.weather.done=true;
    WifiTemporaryLease lease;
    auto result=wifi_manager_open_temporary(RadioJob::Weather,lease);
    switch(result){
        case WifiTemporaryResult::Disabled:e.weather.status=WifiDisabled;break;
        case WifiTemporaryResult::Busy:e.weather.status=WifiBusy;break;
        case WifiTemporaryResult::NoCredentials:e.weather.status=NoCredentials;break;
        case WifiTemporaryResult::Timeout:e.weather.status=WifiTimeout;break;
        case WifiTemporaryResult::Connected:{
            if(!network_access_external("Weather",host,"HTTPS")){e.weather.status=InternetOff;break;}
            if(!radio_mode_allows(RadioKind::Wifi)||radio_manager_stats().suspended){e.weather.status=WifiDisabled;break;}
            post(Requesting,false);
            char url[448];
            snprintf(url,sizeof(url),"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                "&current=temperature_2m,relative_humidity_2m,surface_pressure"
                "&daily=temperature_2m_max,temperature_2m_min,rain_sum,showers_sum,precipitation_probability_max,wind_gusts_10m_max,weather_code"
                "&timezone=auto&forecast_days=4",point.lat,point.lon);
            e.weather.status=fetch_verified(url,e);
            if(e.weather.status==Success){
                e.weather.saved_at=millis();e.weather.saved_epoch=epoch_now();
                persist(e.weather.sample,e.weather.saved_epoch);
            }
            break;
        }
    }
    wifi_manager_close_temporary(lease);
    event_publish(e);
    tw_memory::stack_leave(MemoryOwner::Weather,8192);vTaskDelete(nullptr);
}
bool launch(const GpsSnapshot& fix){
    auto* point=new(std::nothrow) Point{fix.lat,fix.lon};
    if(!point){status="Out of memory";fetching=false;return false;}
    status="Connecting WiFi";
    if(watch_tasks::start_background(fetch_task,"weather",8192,point)!=pdPASS){
        delete point;status="Worker unavailable";fetching=false;return false;
    }
    return true;
}
bool ready(GpsSnapshot& fix){
    fix=gps_manager_fix();
    return gps_manager_powered()&&fix.fresh(millis(),5000)&&fix.satellites>=4&&std::isfinite(fix.lat)&&std::isfinite(fix.lon)&&fabs(fix.lat)<=90&&fabs(fix.lon)<=180;
}
void stop_wait(const char* reason){
    gps_manager_release(GpsClient::Weather);waiting_gps=false;fetching=false;status=reason;
}
}
void weather_init(){
    Preferences p;if(!p.begin("weather",true))return;
    size_t size=p.getBytesLength("sample");
    if(size==sizeof(WeatherBlob)){
        WeatherBlob b{};if(p.getBytes("sample",&b,sizeof(b))==sizeof(b)&&b.magic==0x57570002){saved_epoch=b.saved_epoch;s_sample=b.sample;}
    }else if(size==sizeof(LegacyBlob)){
        LegacyBlob b{};if(p.getBytes("sample",&b,sizeof(b))==sizeof(b)&&b.magic==0x5757&&b.valid){
            s_sample.valid=true;s_sample.temp_c=b.temp_c;s_sample.humidity_pct=b.humidity_pct;s_sample.pressure_hpa=b.pressure_hpa;saved_epoch=b.saved_epoch;
        }
    }
    p.end();same_boot=false;if(s_sample.valid)status="Cached";
}
bool weather_fetch_async(){
    if(fetching)return false;
    if(!network_access_enabled()){network_access_external("Weather",host,"HTTPS");status="Internet OFF";return false;}
    if(!radio_mode_allows(RadioKind::Wifi)){status="WiFi OFF";return false;}
    if(!radio_mode_allows(RadioKind::Gps)){status="GPS OFF";return false;}
    if(radio_job_busy()||radio_manager_stats().suspended){status="Radio busy";return false;}
    GpsSnapshot fix;fetching=true;
    if(ready(fix))return launch(fix);
    if(!gps_manager_acquire(GpsClient::Weather)){status="GPS unavailable";fetching=false;return false;}
    waiting_gps=true;gps_started=millis();status="Acquiring GPS";
    return true;
}
void weather_bg_tick(){
    if(!ui_task_is_owner())return;
    if(waiting_gps){
        if(!network_access_enabled()){stop_wait("Internet OFF");return;}
        if(!radio_mode_allows(RadioKind::Wifi)||!radio_mode_allows(RadioKind::Gps)||radio_manager_stats().suspended||
           !gps_manager_has_owner(GpsClient::Weather)){stop_wait("Refresh cancelled");return;}
        GpsSnapshot fix;
        if(ready(fix)){gps_manager_release(GpsClient::Weather);waiting_gps=false;launch(fix);}
        else if(uint32_t(millis()-gps_started)>=gps_timeout_ms)stop_wait("GPS fix timed out");
    }
    UiEvent e;if(!event_take(UiEventKind::Weather,e))return;
    switch(e.weather.status){
        case Connecting:status="Connecting WiFi";break;
        case Requesting:status="Fetching forecast";break;
        case WifiDisabled:status="WiFi unavailable";break;
        case WifiBusy:status="Radio busy";break;
        case NoCredentials:status="No permitted WiFi";break;
        case WifiTimeout:status="WiFi timed out";break;
        case InternetOff:status="Internet OFF";break;
        case HttpError:snprintf(http_status,sizeof(http_status),"Weather HTTP %d",e.value);status=http_status;break;
        case TlsHttpError:status="HTTPS/TLS connection failed";break;
        case TlsUnavailable:status="TLS trust unavailable";break;
        case ParseError:status="Invalid weather data";break;
        case Success:s_sample=e.weather.sample;saved_at=e.weather.saved_at;saved_epoch=e.weather.saved_epoch;same_boot=true;
            status=s_sample.forecast_valid?"OK":"Forecast unavailable";break;
    }
    if(e.weather.done)fetching=false;
}
bool weather_is_fetching(){return fetching;}
WeatherSample weather_get(){
    auto sample=s_sample;weather_set_age(sample,saved_epoch,epoch_now(),uint32_t(millis()-saved_at),same_boot);return sample;
}
const char* weather_last_status_text(){return status;}
