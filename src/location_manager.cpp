#include "location_manager.h"
#include "ble_link_power.h"
#include "gps_history.h"
#include "gps_manager.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "radio_manager.h"
#include "tool_policy.h"
#include "webpanel.h"
#include <LilyGoLib.h>
#include <ctime>

namespace location {
namespace {
Position hint;
uint32_t received=0,peer=0;
bool permitted(Source source,uint32_t token){
    if(pin_lock_active() || power_screen_off() || power_screen_locked() || power_shutting_down() ||
       !radio_mode_allows(RadioKind::Gps) || !tool_policy_enabled("GPS") ||
       !tool_policy_enabled("tool:gps/map"))return false;
    if(source==Source::Ble)return ble_link_matches(token);
    return source==Source::Panel && webpanel_is_running() && webpanel_session_remaining_ms() && !webpanel_is_paused() &&
           tool_policy_enabled("tool:gps/status") &&
           webpanel_access()==PanelAccess::Manage && radio_mode_allows(RadioKind::Wifi);
}
bool accept(Source source,uint32_t token,const PhoneHint& p){
    if(!p.accuracy_m || p.accuracy_m>100 || p.age_ms>10000 ||
       !std::isfinite(p.lat) || !std::isfinite(p.lon) ||
       std::fabs(p.lat)>90 || std::fabs(p.lon)>180 || !permitted(source,token))return false;
    received=millis();peer=token;
    hint={source,p.lat,p.lon,p.age_ms,float(p.accuracy_m)};
    return true;
}
}
void clear(Source source){
    if(hint.source==source){hint={};peer=received=0;}
}
bool from_panel(const PhoneHint& p){return accept(Source::Panel,0,p);}
bool from_ble(uint32_t token,const PhoneHint& p){return accept(Source::Ble,token,p);}
void tick(){
    if(!hint.phone())return;
    if(uint32_t(millis()-received)>=hint_lifetime-hint.age_ms || !permitted(hint.source,peer))
        clear(hint.source);
}
Position for_map(const GpsSnapshot& watch,uint32_t now,bool allow_phone){
    if(gps_manager_location_active() && watch.navigation_ready(now)){
        clear(hint.source);
        return {watch.external?Source::External:Source::Watch,watch.lat,watch.lon,uint32_t(now-watch.fix_ms),
                watch.accuracy_valid?watch.accuracy_m:0};
    }
    tick();
    if(allow_phone && hint.phone()){
        Position p=hint;
        p.age_ms+=uint32_t(millis()-received);
        if(p.age_ms<hint_lifetime)return p;
    }
    const auto last=gps_snapshot_last_known();
    if(last.valid && last.coordinates_valid())
        return {Source::Recent,last.lat,last.lon,uint32_t(now-last.fix_ms),last.accuracy_valid?last.accuracy_m:0};
    GpsHistoryRecord saved;
    if(!gps_history_last(saved) || !gps_history_record_valid(saved))return {};
    const int64_t age=int64_t(time(nullptr))-saved.utc;
    return {Source::History,saved.lat,saved.lon,
            age>=0 && age<4294967?uint32_t(age*1000):UINT32_MAX,
            (saved.flags&HistoryAccuracy)?saved.accuracy:0};
}
bool weather_reusable(const GpsSnapshot& f,uint32_t now){
    // Weather covers a region. Do not forward companion positions to a service.
    return f.fresh(now,60000) && f.satellites>=4 && f.quality(now,60000)!=GpsFixQuality::Weak &&
           (!f.speed_valid || (f.speed_kmph>=0 && f.speed_kmph<=30)) &&
           (!f.accuracy_valid || (f.accuracy_m>0 && f.accuracy_m<=100));
}
}
