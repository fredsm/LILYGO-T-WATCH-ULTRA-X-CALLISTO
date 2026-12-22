#include "task_policy.h"
#include "memory_manager.h"
#include "weather.h"
#include "radio_manager.h"
#include "event_manager.h"
#include "wifi_manager.h"
#include "gps_manager.h"
#include "location_manager.h"
#include "network_access.h"
#include "connectivity_manager.h"
#include "phone_relay.h"
#include "phone_https.h"
#include "ble_smart_link_manager.h"
#include <Arduino.h>
#include "tls_policy.h"
#include <esp_timer.h>
#include <Preferences.h>
#include <new>
#include <ctime>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
WeatherSample s_sample{};
uint32_t saved_at=0,saved_epoch=0,gps_started=0;
bool same_boot=false,worker_running=false,waiting_gps=false,deferred_fresh=false;
bool attempted=false,last_attempt_success=false;
const char* status="Tap to refresh";
char http_status[24];
constexpr const char* host="api.open-meteo.com";
constexpr uint32_t gps_timeout_ms=5*60*1000;
constexpr uint32_t gps_notice_ms=30000;
const char* gps_notice="";uint32_t gps_notice_at=0;
char gps_progress[32];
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
struct Point {
    double lat,lon;
    Point(double latitude=0,double longitude=0):lat(latitude),lon(longitude){}
};
struct LocationBlob {uint32_t magic=0x57574c01;int32_t lat_e4=0,lon_e4=0;};
Point last_location,last_attempt,deferred_point,phone_pending_point;
bool phone_pending=false;uint32_t phone_pending_at=0;
struct FetchRequest {Point point;uint32_t phone_token;};
bool have_location=false,have_stored_location=false;
LocationBlob stored_location;
bool valid_location(double lat,double lon){return std::isfinite(lat)&&std::isfinite(lon)&&fabs(lat)<=90&&fabs(lon)<=180;}
Point from_fix(const GpsSnapshot& f){return {std::round(f.lat*10000)/10000,std::round(f.lon*10000)/10000};}
bool materially_different(const Point& a,const Point& b){return fabs(a.lat-b.lat)>=0.01||fabs(a.lon-b.lon)>=0.01;}
void remember(Point p){
    if(!valid_location(p.lat,p.lon))return;
    last_location=p;have_location=true;
    LocationBlob b;b.lat_e4=int32_t(std::lround(p.lat*10000));b.lon_e4=int32_t(std::lround(p.lon*10000));
    // Weather-only cache: round to request precision, avoid flash writes
    // for tiny GPS jitter. Store locally on an explicit weather refresh.
    if(have_stored_location&&std::abs(b.lat_e4-stored_location.lat_e4)<10&&std::abs(b.lon_e4-stored_location.lon_e4)<10)return;
    Preferences prefs;if(!prefs.begin("weather",false))return;
    if(prefs.putBytes("location",&b,sizeof(b))==sizeof(b)){stored_location=b;have_stored_location=true;}
    prefs.end();
}
void gps_note(const char* text){gps_notice=text;gps_notice_at=millis();}
bool lookup_allowed(){return network_access_enabled()&&(radio_mode_allows(RadioKind::Wifi)||(radio_mode_allows(RadioKind::Bluetooth)&&smart_link_manager_enabled()))&&!radio_manager_stats().suspended;}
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
    auto request=*static_cast<FetchRequest*>(data);delete static_cast<FetchRequest*>(data);
    Point point=request.point;
    UiEvent e;e.kind=UiEventKind::Weather;e.weather.done=true;
    char url[448];
    snprintf(url,sizeof(url),"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
        "&current=temperature_2m,relative_humidity_2m,surface_pressure"
        "&daily=temperature_2m_max,temperature_2m_min,rain_sum,showers_sum,precipitation_probability_max,wind_gusts_10m_max,weather_code"
        "&timezone=auto&forecast_days=4",point.lat,point.lon);
    if(request.phone_token){
        constexpr size_t cap=8193;
        auto* body=static_cast<char*>(tw_memory::allocate(MemoryOwner::Weather,cap));
        post(Requesting,false);
        if(!body){phone_relay_release(request.phone_token);e.weather.status=ParseError;}
        else{
            int code=0;
            auto result=phone_https_get(request.phone_token,host,url+std::strlen("https://api.open-meteo.com"),body,cap,code);
            e.value=code;
            e.weather.status=result==PhoneHttpsResult::Ok?(weather_parse_response(body,e.weather.sample)?Success:ParseError):
                result==PhoneHttpsResult::Http?HttpError:result==PhoneHttpsResult::Invalid?ParseError:TlsHttpError;
            tw_memory::release(MemoryOwner::Weather,body,cap);
        }
    }else{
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
                post(Requesting,false);e.weather.status=fetch_verified(url,e);break;
            }
        }
        wifi_manager_close_temporary(lease);
    }
    if(e.weather.status==Success&&network_access_enabled()){
        e.weather.saved_at=millis();e.weather.saved_epoch=epoch_now();persist(e.weather.sample,e.weather.saved_epoch);
    }else if(!network_access_enabled())e.weather.status=InternetOff;
    event_publish(e);
    tw_memory::stack_leave(MemoryOwner::Weather,8192);vTaskDelete(nullptr);
}
bool launch(Point location,bool allow_wait=true){
    if(worker_running||!lookup_allowed())return false;
    auto route=connectivity_manager_status();uint32_t token=0;
    if(route.internet.gateway==ConnectivityGateway::BlePhone&&route.internet.usable()){
        token=connectivity_manager_reserve_https("Weather",host);
        if(!token){status="Phone relay busy";return false;}
    }else if(allow_wait&&route.phone_generation&&route.internet.readiness==ConnectivityReadiness::PhoneStatusUnknown){
        connectivity_manager_refresh_phone();phone_pending=true;phone_pending_at=millis();phone_pending_point=location;
        status="Checking phone network";return true;
    }else if(!radio_mode_allows(RadioKind::Wifi)){status=connectivity_route_name(route.internet);return false;}
    if(token&&!tw_memory::optional_stack_ready(8192,false)){phone_relay_release(token);status="Out of memory";return false;}
    auto* point=new(std::nothrow) FetchRequest{location,token};
    if(!point){phone_relay_release(token);status="Out of memory";return false;}
    status=token?"Connecting phone":"Connecting WiFi";
    if(watch_tasks::start_background(fetch_task,"weather",8192,point)!=pdPASS){
        delete point;phone_relay_release(token);status="Worker unavailable";return false;
    }
    worker_running=true;attempted=true;last_attempt=location;last_attempt_success=false;
    return true;
}
bool ready(GpsSnapshot& fix){
    fix=gps_manager_internal_fix();
    // A fresh valid RMC/GGA position is enough for regional weather.
    // Satellite count comes in a separate sentence and may be unavailable.
    return gps_manager_powered()&&fix.fresh(millis(),5000)&&valid_location(fix.lat,fix.lon);
}
void stop_wait(const char* note,const char* reason){
    gps_manager_release(GpsClient::Weather);waiting_gps=false;gps_note(note);
    if(!worker_running&&!attempted)status=reason;
}
void got_fix(const GpsSnapshot& fix){
    const auto point=from_fix(fix);
    gps_manager_release(GpsClient::Weather);waiting_gps=false;gps_note("GPS fixed");
    remember(point);
    // Don't make the user wait for the fix to see cached-location weather;
    // refetch at the new position only if it moved materially (about 1 km)
    // or there was no successful prior lookup. Never overlap HTTP workers.
    if(!attempted||materially_different(last_attempt,point)||(!worker_running&&!last_attempt_success)){
        if(phone_pending){phone_pending_point=point;}
        else if(worker_running){deferred_point=point;deferred_fresh=true;}
        else if(lookup_allowed())launch(point);
    }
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
    LocationBlob b{};
    if(p.getBytesLength("location")==sizeof(b)&&p.getBytes("location",&b,sizeof(b))==sizeof(b)&&b.magic==0x57574c01&&valid_location(b.lat_e4/10000.0,b.lon_e4/10000.0)){
        stored_location=b;have_stored_location=have_location=true;last_location={b.lat_e4/10000.0,b.lon_e4/10000.0};
    }
    p.end();same_boot=false;if(s_sample.valid)status="Cached";
}
bool weather_fetch_async(){
    if(worker_running||waiting_gps||deferred_fresh||phone_pending)return false;
    gps_notice="";attempted=false;last_attempt_success=false;
    if(!network_access_enabled()){network_access_external("Weather",host,"HTTPS");status="Internet OFF";return false;}
    if(!lookup_allowed()){status="No permitted gateway";return false;}
    if(radio_job_busy()||radio_manager_stats().suspended){status="Radio busy";return false;}
    GpsSnapshot fix;
    if(ready(fix)){auto point=from_fix(fix);remember(point);return launch(point);}
    // Prefer the newest previously valid fix from any GPS consumer, falling
    // back to the last weather location persisted across reboots.
    auto previous=gps_snapshot_last_known();
    if(previous.valid&&valid_location(previous.lat,previous.lon))remember(from_fix(previous));
    if(location::weather_reusable(previous,millis())){
        gps_note("Recent watch fix");
        return launch(from_fix(previous));
    }
    bool started=have_location&&launch(last_location);
    if(radio_mode_allows(RadioKind::Gps)&&gps_manager_acquire(GpsClient::Weather)){
        waiting_gps=true;gps_started=millis();if(!started)status="Acquiring GPS";
        return true;
    }
    // Explicit GPS OFF or unavailable does not prevent a cached lookup.
    if(!started&&!have_location)status=radio_mode_allows(RadioKind::Gps)?"GPS unavailable":"GPS OFF";
    return started;
}
void weather_bg_tick(){
    if(!ui_task_is_owner())return;
    if(phone_pending){
        auto route=connectivity_manager_status();
        if(!lookup_allowed()){phone_pending=false;status="Refresh cancelled";}
        else if(route.internet.readiness!=ConnectivityReadiness::PhoneStatusUnknown||
                uint32_t(millis()-phone_pending_at)>=phone_gateway::request_timeout_ms){
            phone_pending=false;launch(phone_pending_point,false);
        }
    }
    if(waiting_gps){
        if(!lookup_allowed()||!radio_mode_allows(RadioKind::Gps)||!gps_manager_has_owner(GpsClient::Weather))
            stop_wait("GPS cancelled","Refresh cancelled");
        else{
            GpsSnapshot fix;
            if(ready(fix))got_fix(fix);
            else if(uint32_t(millis()-gps_started)>=gps_timeout_ms)stop_wait("GPS timeout","GPS fix timed out");
        }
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
    if(e.weather.done){
        worker_running=false;last_attempt_success=e.weather.status==Success;
        if(deferred_fresh){deferred_fresh=false;if(lookup_allowed())launch(deferred_point);}
    }
}
bool weather_is_fetching(){return worker_running||waiting_gps||deferred_fresh||phone_pending;}
const char* weather_gps_status_text(){
    if(waiting_gps){unsigned elapsed=uint32_t(millis()-gps_started)/1000;snprintf(gps_progress,sizeof(gps_progress),"GPS seeking %u:%02u",elapsed/60,elapsed%60);return gps_progress;}
    return uint32_t(millis()-gps_notice_at)<gps_notice_ms?gps_notice:"";
}
WeatherSample weather_get(){
    auto sample=s_sample;weather_set_age(sample,saved_epoch,epoch_now(),uint32_t(millis()-saved_at),same_boot);return sample;
}
const char* weather_last_status_text(){return status;}
