#include "radio_manager.h"
#ifdef TWATCH_SIMULATOR
#include <chrono>
#include <mutex>
#include <thread>
#else
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include <esp_bt.h>
#include <esp_heap_caps.h>
#endif

namespace {
#ifdef TWATCH_SIMULATOR
std::recursive_timed_mutex transition;
std::mutex metadata;
struct Guard { std::lock_guard<std::mutex> lock{metadata}; };
using Owner = std::thread::id;
Owner current(){return std::this_thread::get_id();}
uint64_t now(){
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
bool take(){return transition.try_lock_for(std::chrono::milliseconds(20));}
void give(){transition.unlock();}
bool ble_live(){return false;}
#else
StaticSemaphore_t transition_memory;
SemaphoreHandle_t transition=nullptr;
portMUX_TYPE metadata=portMUX_INITIALIZER_UNLOCKED;
struct Guard {Guard(){portENTER_CRITICAL(&metadata);}~Guard(){portEXIT_CRITICAL(&metadata);}};
using Owner = TaskHandle_t;
Owner current(){return xTaskGetCurrentTaskHandle();}
uint64_t now(){return esp_timer_get_time();}
bool take(){return transition && xSemaphoreTakeRecursive(transition,pdMS_TO_TICKS(20))==pdTRUE;}
void give(){xSemaphoreGiveRecursive(transition);}
bool ble_live(){return esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE;}
#endif
RadioStats stats;
RadioDemandHook demand_hook=nullptr;
RadioBleYieldHook ble_yield_hook=nullptr;
Owner ble_yield_ui{};
bool usb_spi_paused=false;
RadioMode modes[RADIO_KIND_COUNT]={}; // zero is Auto
Owner owner{};
RadioSession radio_session=RadioSession::None;
Owner session_owner{};
uint64_t job_started=0;
}
RadioMode radio_mode(RadioKind kind){Guard g;auto i=static_cast<unsigned>(kind);return i<RADIO_KIND_COUNT?modes[i]:RadioMode::Off;}
void radio_set_mode_policy(RadioKind kind,RadioMode mode){Guard g;auto i=static_cast<unsigned>(kind);if(i<RADIO_KIND_COUNT&&static_cast<unsigned>(mode)<=static_cast<unsigned>(RadioMode::Off))modes[i]=mode;}
bool radio_mode_allows(RadioKind kind){
    Guard g;const auto i=static_cast<unsigned>(kind);
    return i<RADIO_KIND_COUNT&&modes[i]!=RadioMode::Off&&
        !(usb_spi_paused&&(kind==RadioKind::LoRa||kind==RadioKind::Nfc));
}
void radio_set_usb_spi_paused(bool paused){Guard g;usb_spi_paused=paused;}
bool radio_usb_spi_paused(){Guard g;return usb_spi_paused;}
const char* radio_mode_name(RadioMode mode){
    switch(mode){case RadioMode::On:return "On";case RadioMode::Off:return "Off";default:return "Auto";}
}
void radio_manager_init(){
#ifndef TWATCH_SIMULATOR
    if(!transition)transition=xSemaphoreCreateRecursiveMutexStatic(&transition_memory);
    configASSERT(transition);
#endif
}
bool radio_transition_enter(){
    if(take())return true;
    {Guard g;++stats.lock_timeouts;}
    radio_note_failure(RadioFailure::LockTimeout,"transition lock");return false;
}
void radio_transition_leave(){give();}
bool radio_action_allowed(RadioAction action,bool wifi,bool ble){
    RadioBleYieldHook yield=nullptr;bool yield_ui=false;
    RadioFailure reason=RadioFailure::None;
    {Guard g;
    const bool wifi_action=action==RadioAction::WifiUp || action==RadioAction::WifiChange || action==RadioAction::WifiDown;
    const bool job_active=stats.job!=RadioJob::None;
    const bool own=job_active && owner==current();
    if(wifi_action && job_active && !own)reason=RadioFailure::Busy;
    if(radio_session!=RadioSession::None && session_owner!=current())reason=RadioFailure::Busy;
    if(action==RadioAction::WifiUp && ble)reason=RadioFailure::OtherRadio;
    if(action==RadioAction::BleUp && wifi)reason=RadioFailure::OtherRadio;
    if(action==RadioAction::BleUp && job_active)reason=RadioFailure::Busy;
    if(stats.suspended && !own && action!=RadioAction::WifiDown && action!=RadioAction::BleDown)reason=RadioFailure::Suspended;
    // Off is a hard admission cutoff, not a request to release one lease.
    if((action==RadioAction::WifiUp||action==RadioAction::WifiChange)&&modes[0]==RadioMode::Off)
        reason=RadioFailure::Disabled;
    if(action==RadioAction::BleUp&&modes[1]==RadioMode::Off)reason=RadioFailure::Disabled;
    if(reason==RadioFailure::OtherRadio&&action==RadioAction::WifiUp&&
       (!job_active||own)&&(radio_session==RadioSession::None||session_owner==current())&&!stats.suspended){
        yield=ble_yield_hook;yield_ui=ble_yield_ui==current();
    }
    if(!yield&&reason!=RadioFailure::None)++stats.rejected;}
    // Recheck admission after UI-owned cooperative teardown. A worker never
    // reports success here; it must leave and retry using normal admission.
    if(yield){
        if(yield(yield_ui))return radio_action_allowed(action,wifi,false);
        Guard g;++stats.rejected;
    }
    if(reason!=RadioFailure::None)radio_note_failure(reason,"radio admission");
    return reason==RadioFailure::None;
}
void radio_action_record(RadioAction action,bool success,uint64_t us){
    Guard g;
    bool wifi=action==RadioAction::WifiUp || action==RadioAction::WifiDown || action==RadioAction::WifiChange;
    auto& calls=wifi?stats.wifi_calls:stats.ble_calls;
    auto& maximum=wifi?stats.wifi_max_us:stats.ble_max_us;
    ++calls;
    if(!success)++stats.failures;
    if(us>maximum)maximum=us>UINT32_MAX?UINT32_MAX:uint32_t(us);
}
void radio_set_demand_hook(RadioDemandHook hook){
    Guard g;demand_hook=hook;
}
void radio_set_ble_yield_hook(RadioBleYieldHook hook){Guard g;ble_yield_hook=hook;ble_yield_ui=current();}
bool radio_session_begin(RadioSession session){
    RadioTransition lock;
    if(!lock)return false;
    RadioDemandHook notify;
    {
        Guard g;
        if(((session==RadioSession::ESPNow||session==RadioSession::Panel)&&modes[0]==RadioMode::Off)||session==RadioSession::None||radio_session!=RadioSession::None||stats.job!=RadioJob::None||stats.suspended){
            ++stats.rejected;return false;
        }
        radio_session=session;session_owner=current();
        notify=demand_hook;
    }
    if(notify)notify(RadioJob::None,session);
    return true;
}
// Release metadata even when the driver lock is temporarily unavailable.
// Re-read the current owner after taking the transition lock in case a new
// job has already started. The periodic policy check also repairs drift.
static void refresh_radio_demand(RadioDemandHook notify){
    if(!notify)return;
    RadioTransition lock;
    if(lock)notify(radio_manager_stats().job,radio_session_active());
}
void radio_session_end(RadioSession session){
    RadioDemandHook notify=nullptr;
    {
        Guard g;
        if(radio_session==session && session!=RadioSession::None && session_owner==current()){
            radio_session=RadioSession::None;session_owner=Owner{};
            notify=demand_hook;
        }
    }
    refresh_radio_demand(notify);
}
RadioSession radio_session_active(){Guard g;return radio_session;}
bool radio_job_begin(RadioJob job){
    RadioTransition lock;
    if(!lock)return false;
    bool bt=ble_live();
    RadioBleYieldHook yield=nullptr;bool yield_ui=false;
    {Guard g;if(bt&&modes[0]!=RadioMode::Off&&job!=RadioJob::None&&!stats.suspended&&
       stats.job==RadioJob::None&&radio_session==RadioSession::None){yield=ble_yield_hook;yield_ui=ble_yield_ui==current();}}
    if(yield&&yield(yield_ui))bt=ble_live();
    RadioDemandHook notify;
    {
        Guard g;
        if(modes[0]==RadioMode::Off||job==RadioJob::None || stats.suspended || stats.job!=RadioJob::None || radio_session!=RadioSession::None || bt){
            ++stats.rejected;return false;
        }
        stats.job=job;owner=current();job_started=now();
        notify=demand_hook;
    }
    if(notify)notify(job,RadioSession::None);
    return true;
}
void radio_job_end(RadioJob job){
    RadioDemandHook notify=nullptr;
    {
        Guard g;
        if(stats.job==job && job!=RadioJob::None && owner==current()){
            stats.job=RadioJob::None;owner=Owner{};++stats.completed;
            notify=demand_hook;
        }
    }
    refresh_radio_demand(notify);
}
bool radio_job_busy(){Guard g;return stats.job!=RadioJob::None;}
void radio_manager_suspend(bool suspend){Guard g;stats.suspended=suspend;}
RadioStats radio_manager_stats(){
    Guard g;
    auto s=stats;
    if(s.job!=RadioJob::None)s.job_ms=uint32_t((now()-job_started)/1000);
    return s;
}
const char* radio_job_name(RadioJob job){
    switch(job){
        case RadioJob::Weather:return "Weather";
        case RadioJob::TimeSync:return "Time sync";
        case RadioJob::Adsb:return "Aircraft";
        case RadioJob::Voice:return "Voice";
        case RadioJob::Layout:return "Layout download";
        case RadioJob::Addon:return "Add-on HTTPS";
        case RadioJob::WifiConnect:return "WiFi connect";
        case RadioJob::WifiDiscovery:return "WiFi discovery";
        case RadioJob::WifiMonitor:return "WiFi monitor";
        case RadioJob::ApiClient:return "API client";
        case RadioJob::Maps:return "Maps HTTPS"; case RadioJob::GpsAssist:return "GPS assistance"; case RadioJob::GpsExternal:return "External GPS";
        default:return "Idle";
    }
}

void radio_clear_failure(){
    Guard g;stats.last_failure=RadioFailure::None;stats.last_stage="-";stats.last_error=0;
    stats.failure_free=stats.failure_largest=0;
}
void radio_note_failure(RadioFailure reason,const char* stage,int32_t error){
    uint32_t free=0,largest=0;
#ifndef TWATCH_SIMULATOR
    free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
#endif
    Guard g;stats.last_failure=reason;stats.last_stage=stage;stats.last_error=error;
    stats.failure_free=free;stats.failure_largest=largest;
}
const char* radio_failure_name(RadioFailure reason){
    switch(reason){
        case RadioFailure::Busy:return "Radio busy";
        case RadioFailure::OtherRadio:return "Turn other radio off";
        case RadioFailure::Suspended:return "Radio suspended";
        case RadioFailure::LockTimeout:return "Radio lock busy";
        case RadioFailure::Driver:return "Radio driver error";
        case RadioFailure::LowMemory:return "Low internal RAM";
        case RadioFailure::Disabled:return "Radio mode Off";
        default:return "None";
    }
}
