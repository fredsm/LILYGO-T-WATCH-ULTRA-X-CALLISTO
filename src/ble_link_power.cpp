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
uint8_t address[6]{};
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
    uint8_t peer[6]{};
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
    memset(address,0,sizeof(address));
    policy.reset(millis());
    Guard guard;result={};
}
uint32_t ble_link_attach(const uint8_t peer[6]){
#ifndef TWATCH_SIMULATOR
    // No migrated connection transport yet; never call Bluedroid GAP.
    if(!ble_legacy_gatt_available())return 0;
#endif
    if(!peer || ble_link_active() || radio_control_driver_busy())return 0;
    RadioTransition lock;
    if(!lock || !radio_mode_allows(RadioKind::Bluetooth) || radio_manager_stats().suspended ||
       ble_stack_user_count()!=1 || bluetooth_manager_exclusive_active() || !bluetooth_manager_powered())return 0;
    ble_link_reset();
    memcpy(address,peer,sizeof(address));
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
void ble_link_result(const uint8_t peer[6],bool ok,uint16_t interval,uint16_t latency){
    Guard guard;
    if(!result.waiting || !peer || memcmp(peer,result.peer,6))return;
    result.waiting=false;result.ready=true;result.ok=ok;
    result.interval=interval;result.latency=latency;
}
void ble_link_tick(uint32_t now,bool saving){
#ifndef TWATCH_SIMULATOR
    if(!ble_legacy_gatt_available())return;
#endif
    if(!session)return;
    if(!ble_link_active() || radio_manager_stats().suspended){ble_link_reset();return;}
    if(radio_control_driver_busy())return;
    Completion reply;
    {
        Guard guard;
        if(result.ready){reply=result;result={};}
    }
    if(reply.ready)policy.finish(now,reply.ok,reply.interval,reply.latency);
    const bool competing=ble_stack_user_count()>1 || ble_scan_active();
    if(!policy.poll(now,saving,competing))return;
    RadioTransition lock;
    if(!lock || !ble_link_active() || radio_control_driver_busy() || radio_manager_stats().suspended){
        policy.finish(now,false);return;
    }
    const auto timing=BleTiming::for_profile(policy.sent);
    esp_ble_conn_update_params_t request{};
    memcpy(request.bda,address,6);
    request.min_int=timing.minimum;request.max_int=timing.maximum;
    request.latency=timing.latency;
    request.timeout=500; // 5 seconds, in 10 ms units
    {
        Guard guard;
        result={};result.waiting=true;memcpy(result.peer,address,6);
    }
    if(esp_ble_gap_update_conn_params(&request)!=0){
        policy.finish(now,false);
        Guard guard;result={};
    }
}
