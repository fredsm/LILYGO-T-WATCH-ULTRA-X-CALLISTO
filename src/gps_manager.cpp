#include "diagnostic_log.h"
#include "gps_manager.h"
#include "gps_service.h"
#include "gps_history.h"
#include "tool_policy.h"
#include "radio_manager.h"
#include <LilyGoLib.h>
#include <math.h>
void clock_screen_set_gps_active(bool active);

namespace {
uint32_t owners=0,paused=0;
uint32_t client_mask(GpsClient c){return unsigned(c)<unsigned(GpsClient::Count)?1u<<unsigned(c):0;}
void enable(){
    Serial1.end();
#ifndef TWATCH_SIMULATOR
    Serial1.setRxBufferSize(1024);
#endif
    instance.powerControl(POWER_GPS,true);
    gps_service_session(true);
    gps_history_begin();
    clock_screen_set_gps_active(true);
}
void disable(){
    gps_history_tick(true);
    gps_service_session(false);
    instance.powerControl(POWER_GPS,false);
    Serial1.end();
    clock_screen_set_gps_active(false);
}
}
bool gps_manager_acquire(GpsClient c){
    const auto b=client_mask(c);
    if(!b||!tool_policy_enabled("GPS")||!radio_mode_allows(RadioKind::Gps)||radio_manager_stats().suspended)return false;
    const char* child=nullptr;
    switch(c){
        case GpsClient::Car:child="tool:gps/car";break;
        case GpsClient::Map:child="tool:gps/map";break;
        case GpsClient::Waypoints:child="tool:gps/waypoints";break;
        case GpsClient::Track:child="tool:gps/track";break;
        case GpsClient::Adsb:child="tool:api/adsb";break;
        default:break;
    }
    if(child&&!tool_policy_enabled(child))return false;
    if(owners&b)return true;
    const bool first=!owners;owners|=b;
    if(first)enable();
    CALLISTO_LOG(ToolId::Gps, Debug, GpsClaim);
    return true;
}
void gps_manager_release(GpsClient c){
    const auto b=client_mask(c);paused&=~b;
    if(!(owners&b))return;
    owners&=~b;if(!owners)disable();
}
void gps_manager_force_off(){paused=0;if(owners){owners=0;disable();}}
void gps_manager_pause_foreground(){
    const auto mask=client_mask(GpsClient::Car)|client_mask(GpsClient::Map)|client_mask(GpsClient::Waypoints);
    paused=owners&mask;if(paused){owners&=~mask;if(!owners)disable();}
}
void gps_manager_resume_foreground(){
    const auto mask=paused;paused=0;if(!mask||!tool_policy_enabled("GPS")||!radio_mode_allows(RadioKind::Gps)||radio_manager_stats().suspended)return;
    const bool first=!owners;owners|=mask;if(first)enable();
}
bool gps_manager_powered(){return owners!=0;}
bool gps_manager_has_owner(GpsClient c){return (owners&client_mask(c))!=0;}
uint32_t gps_manager_owners(){return owners;}
const char* gps_manager_client_name(GpsClient c){
    static const char* const names[]={"Manual","Car Finder","Map","Waypoints","Track Logger","Mesh sharing","ADS-B","Wireless survey","Time sync","Weather"};
    return unsigned(c)<unsigned(GpsClient::Count)?names[unsigned(c)]:"Unknown";
}
GpsSnapshot gps_manager_fix(){
#ifdef TWATCH_SIMULATOR
    GpsSnapshot f;
    f.valid=gps_manager_powered()&&instance.gps.location.isValid();
    if(f.valid){f.lat=instance.gps.location.lat();f.lon=instance.gps.location.lng();f.fix_ms=millis();f.satellites=instance.gps.satellites.value();f.altitude_valid=true;f.altitude_m=instance.gps.altitude.meters();f.speed_valid=true;f.speed_kmph=instance.gps.speed.kmph();f.course_valid=true;f.course_deg=instance.gps.course.deg();}
    return f;
#else
    return gps_snapshot();
#endif
}
bool gps_manager_has_fix(){
    auto f=gps_manager_fix();
    return gps_manager_powered()&&f.fresh(millis(),5000)&&f.satellites>=4&&isfinite(f.lat)&&isfinite(f.lon)&&fabs(f.lat)<=90&&fabs(f.lon)<=180;
}
