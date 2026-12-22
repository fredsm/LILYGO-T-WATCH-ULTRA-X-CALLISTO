#include "ble_link_power.h"
#include "bluetooth_manager.h"
#include "radio_control.h"
#include "radio_manager.h"
#include <Arduino.h>
#include <cstring>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include <freertos/FreeRTOS.h>
#endif

namespace {
BleLinkPolicy policy;
uint32_t session=0,serial=0,stack_epoch=0;
uint16_t connection=0xffff;
#ifdef TWATCH_SIMULATOR
std::mutex gate;
struct Guard { std::lock_guard<std::mutex> lock{gate}; };
#else
portMUX_TYPE gate=portMUX_INITIALIZER_UNLOCKED;
struct Guard {Guard(){portENTER_CRITICAL(&gate);} ~Guard(){portEXIT_CRITICAL(&gate);}};
#endif
struct Completion {
    bool waiting=false,ready=false,ok=false;
    uint16_t interval=0,latency=0;
    uint16_t handle=0xffff;
} result;
}

const char* ble_interval_name(BleInterval profile){
    switch(profile){
        case BleInterval::Normal:return "Normal";
        case BleInterval::Performance:return "Performance";
        case BleInterval::Saving:return "Power Saving";
        default:return "Unconfirmed";
    }
}
bool ble_link_active(){
    return session && stack_epoch==ble_stack_epoch() && ble_stack_user_count()>0 &&
        radio_mode_allows(RadioKind::Bluetooth);
}
bool ble_link_matches(uint32_t token){return token && token==session && ble_link_active();}
bool ble_link_transferring(){return ble_link_active() && policy.traffic==BleTraffic::Transfer;}
bool ble_link_idle(){return ble_link_active() && policy.traffic==BleTraffic::Idle;}
BleLinkStats ble_link_stats(){return policy.stats;}
void ble_link_reset(){
    session=0;
    connection=0xffff;
    ble_host_interval_sink(nullptr);
    policy.reset(millis());
    Guard guard;result={};
}
uint32_t ble_link_attach(uint16_t handle){
    if(handle==0xffff || ble_link_active() || radio_control_driver_busy())return 0;
    RadioTransition lock;
    if(!lock || !radio_mode_allows(RadioKind::Bluetooth) || radio_manager_stats().suspended ||
       (ble_stack_user_count()!=1&&!ble_smart_link_owned()) || bluetooth_manager_exclusive_active() || !bluetooth_manager_powered() || !ble_host_link_authenticated(handle))return 0;
    ble_link_reset();
    connection=handle;
    ble_host_interval_sink(ble_link_result);
    stack_epoch=ble_stack_epoch();
    if(++serial==0)++serial;
    session=serial;
    return session;
}
bool ble_link_activity(uint32_t token,BleTraffic traffic){
    if(token!=session || !ble_link_active() || traffic>BleTraffic::Transfer)return false;
    policy.activity(traffic,millis());
    return true;
}
void ble_link_detach(uint32_t token){if(token && token==session)ble_link_reset();}
void ble_link_result(uint16_t handle,bool ok,uint16_t interval,uint16_t latency){
    Guard guard;
    if(!result.waiting || handle!=result.handle)return;
    result.waiting=false;result.ready=true;result.ok=ok;
    result.interval=interval;result.latency=latency;
}
void ble_link_tick(uint32_t now,bool saving){
    if(!session)return;
    if(!ble_link_active() || radio_manager_stats().suspended){ble_link_reset();return;}
    if(radio_control_driver_busy())return;
    RadioTransition lock;
    if(!lock)return;
    if(!ble_host_link_authenticated(connection)){ble_link_reset();return;}
    Completion reply;
    {
        Guard guard;
        if(result.ready){reply=result;result={};}
    }
    if(reply.ready)policy.finish(now,reply.ok,reply.interval,reply.latency);
    const bool competing=ble_stack_user_count()>1 || ble_scan_active();
    if(!policy.poll(now,saving,competing))return;
    if(!ble_link_active() || radio_control_driver_busy() || radio_manager_stats().suspended){
        policy.finish(now,false);return;
    }
    const auto timing=BleTiming::for_profile(policy.sent);
    const BleIntervalRequest request{connection,timing.minimum,timing.maximum,timing.latency,500}; // 5 s
    {
        Guard guard;
        result={};result.waiting=true;result.handle=connection;
    }
    if(!ble_host_interval_update(request)){
        policy.finish(now,false);
        Guard guard;result={};
    }
}
