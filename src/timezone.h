#pragma once
#include <stdint.h>
#include <stddef.h>
#include <time.h>

// UTC RTC, independently configured local display, and opt-in time sources.
enum class TimeSource : uint8_t { Rtc, Manual, Gps, Ntp };
enum class TimeInterval : uint8_t { Manual, OnConnection, Hourly, Daily };
enum class TimeZoneMode : uint8_t { Fixed, Eastern, Central, Mountain, Pacific, Alaska, Hawaii, London, CentralEurope, India, Japan, GpsEstimate, Count };
struct DateTimeConfig {
    TimeSource source=TimeSource::Gps;
    TimeInterval interval=TimeInterval::OnConnection;
    TimeZoneMode zone=TimeZoneMode::GpsEstimate;
    int16_t offset_minutes=0; // fixed or last GPS estimate
    bool daylight=true;
    char primary[96]="pool.ntp.org";
    char secondary[96]="";
};
const DateTimeConfig& timezone_config();
bool timezone_save(const DateTimeConfig& config);
bool timezone_config_valid(const DateTimeConfig& config);
void timezone_legacy_manual(bool enabled); // old SD settings once, before load
void timezone_load_on_boot();
void timezone_init();
bool timezone_bg_urgent();
void timezone_bg_tick();
void timezone_localize(struct tm* utc);
int timezone_offset_minutes(const DateTimeConfig& config,const struct tm& utc);
bool timezone_set_manual(const struct tm& local,const DateTimeConfig& settings);
void timezone_gps_fix(const struct tm& utc,double latitude,double longitude);
bool timezone_sync_now();
const char* timezone_status();
bool timezone_last_sync(struct tm* utc,TimeSource* source);
bool timezone_running();
// UI-owned assistance clock. Never accepts manually set or unverified UTC.
struct GpsAidTime {
    struct tm utc{};
    int64_t epoch=0;
    uint32_t age=0;
    uint16_t uncertainty=0;
    TimeSource source=TimeSource::Rtc;
    bool restored=false,persisted=false;
};
bool timezone_gps_time(GpsAidTime& out);
// Seconds since this boot's last successful clock update; -1 if none.
int32_t timezone_last_sync_age_seconds();
void timezone_format_sync_age(char* out,size_t size);
constexpr uint32_t TIMEZONE_GPS_WAIT_MS=5u*60u*1000u;
// -1 when an explicit GPS acquisition is not in progress.
int32_t timezone_gps_elapsed_seconds();

