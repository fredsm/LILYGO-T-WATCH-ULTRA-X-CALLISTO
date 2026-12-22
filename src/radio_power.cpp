#include "radio_power.h"
#include "ble_link_power.h"
#include "ble_smart_link_gatt.h"
#include "ble_power.h"
#include "mouse_hid.h"
#include "phone_link.h"
#include "radio_control.h"
#include "scan_radio.h"
#include "gps_manager.h"
#include "nfc_manager.h"
#include "subghz_manager.h"
#include "bluetooth_manager.h"
#include "wifi_manager.h"
#include "webpanel.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>

namespace {
BlePowerPolicy ble_policy;
// UI-owned observations only. Never count a sleep or long UI stall as BLE work.
struct BleTimes {
    uint32_t last=0;
    RadioPowerState previous=RadioPowerState::Off;
    uint64_t normal=0,performance=0,saving=0;
    void sample(uint32_t now){
        const uint32_t elapsed=now-last;
        if(elapsed<500)return;
        if(elapsed<=1000){
            if(previous==RadioPowerState::Active)normal+=elapsed;
            if(previous==RadioPowerState::Performance)performance+=elapsed;
            if(previous==RadioPowerState::Reduced)saving+=elapsed;
        }
        last=now;
        previous=radio_power_status(RadioKind::Bluetooth).state;
    }
} ble_times;
// Accessed under RadioTransition, including job admission and driver stop.
// Only a verified, connected station can accrue modem savings.
RadioPowerStatus history;
bool full_startup=false;
uint32_t retry_at=0;
bool busy=false,cooling=false,fallback=false;
uint32_t released_at=0,fallback_at=0;
RadioPowerState tracked=RadioPowerState::Off;
uint32_t since=0;
uint32_t cooldown_left(uint32_t now){
    return cooling?WifiPower::remaining(now,released_at,WifiPower::cooldown_ms):0;
}
uint32_t fallback_left(uint32_t now){
    return fallback?WifiPower::remaining(now,fallback_at,WifiPower::fallback_ms):0;
}
void observe_demand(bool occupied,uint32_t now){
    if(occupied)cooling=false;
    else if(busy){cooling=true;released_at=now;}
    busy=occupied;
    if(!cooldown_left(now))cooling=false;
    if(!fallback_left(now))fallback=false;
}
void start_fallback(uint32_t now){
    fallback=true;
    fallback_at=now;
    ++history.fallbacks;
}
unsigned failures_in_row=0;
wifi_ps_type_t target=WIFI_PS_MIN_MODEM;
const char* policy_name(wifi_ps_type_t value){
    return value==WIFI_PS_NONE?"Performance":value==WIFI_PS_MIN_MODEM?"Normal":"Power Saving";
}
RadioPowerState profile(wifi_ps_type_t value){
    return value==WIFI_PS_NONE?RadioPowerState::Performance:
        value==WIFI_PS_MAX_MODEM?RadioPowerState::Reduced:RadioPowerState::Active;
}
void account(RadioPowerStatus& totals,uint32_t now){
    const auto elapsed=uint32_t(now-since);
    if(tracked==RadioPowerState::Reduced)totals.reduced_ms+=elapsed;
    if(tracked==RadioPowerState::Active)totals.normal_ms+=elapsed;
    if(tracked==RadioPowerState::Performance)totals.performance_ms+=elapsed;
}
void track(RadioPowerState next,RadioPowerReason why){
    const auto now=millis();
    account(history,now);
    since=now;
    if(tracked!=next){
        if(tracked==RadioPowerState::Reduced){
            history.last_wake=why;
            ++history.restores;
        }
        if(next==RadioPowerState::Reduced)++history.reductions;
        tracked=next;
    }
}
void forget(RadioPowerReason why){
    track(RadioPowerState::Off,why);
    history.reason=why;
    target=WIFI_PS_MIN_MODEM;
    failures_in_row=0;
}
bool failure(const char* message){
    track(RadioPowerState::Transition,RadioPowerReason::Driver);
    ++history.failures;
    history.reason=RadioPowerReason::Driver;
    history.last_error=message;
    // Three short retries followed by one health check per 30 seconds.
    static const uint32_t delays[]={500,1000,2000,30000};
    retry_at=millis()+delays[failures_in_row];
    if(failures_in_row<3)++failures_in_row;
    radio_note_failure(RadioFailure::Driver,message);
    return false;
}
// Ordinary traffic uses Arduino's minimum modem sleep even while awake.
// Recheck ownership on every request so screen wake and PM ticks cannot
// override a latency-sensitive job or a LAN Panel sharing the station.
const char* performance_owner(RadioJob job,RadioSession session){
    if(webpanel_is_running() || session==RadioSession::Panel)return "Panel";
    if(session==RadioSession::ESPNow)return "ESP-NOW";
    if(session==RadioSession::Survey && scan_radio_uses(RadioKind::Wifi))return "Wi-Fi survey";
    if(job==RadioJob::WifiMonitor || job==RadioJob::WifiDiscovery)return radio_job_name(job);
    return nullptr;
}
bool verify(wifi_ps_type_t desired){
    if(target!=desired)failures_in_row=0;
    target=desired;
    if(failures_in_row && int32_t(millis()-retry_at)<0)return false;
    wifi_ps_type_t current;
    if(esp_wifi_get_ps(&current)!=0)return failure("Modem read failed");
    if(current!=desired){
        if(esp_wifi_set_ps(desired)!=0)return failure("Modem write failed");
        if(esp_wifi_get_ps(&current)!=0 || current!=desired)return failure("Modem verify failed");
    }
    failures_in_row=0;
    return true;
}
bool apply(RadioPowerAction action,RadioPowerReason why){
    const bool idle=action==RadioPowerAction::Reduce;
    const auto job=radio_manager_stats().job;
    const auto session=radio_session_active();
    const auto* owner=performance_owner(job,session);
    const uint32_t now=millis();
    observe_demand(owner || job!=RadioJob::None || session!=RadioSession::None ||
                   why==RadioPowerReason::Usb,now);
    const auto mode=WiFi.getMode();
    // Periodic reconciliation also clears a startup override if the lock
    // was busy when the last performance-sensitive owner finished.
    if(full_startup && !owner && (mode==WIFI_OFF || mode==WIFI_STA)){
        WiFi.setSleep(true);
        full_startup=false;
    }
    if(!radio_mode_allows(RadioKind::Wifi) || mode!=WIFI_STA){
        forget(RadioPowerReason::Disabled);
        return !idle;
    }
    if(owner)history.last_demand=owner;
    const bool connected=wifi_manager_connected();
    if(!connected && tracked==RadioPowerState::Reduced){
        start_fallback(now);
        why=RadioPowerReason::LostLink;
    }
    const bool save=idle && connected && !busy && !cooling && !fallback;
    if(idle && !save)why=fallback?RadioPowerReason::Fallback:
        cooling?RadioPowerReason::Cooldown:RadioPowerReason::LostLink;
    auto desired=owner?WIFI_PS_NONE:save?WIFI_PS_MAX_MODEM:WIFI_PS_MIN_MODEM;
    if(!verify(desired)){
        if(!save)return false;
        // A failed MAX write or readback must not strand an uncertain modem.
        start_fallback(now);
        why=RadioPowerReason::Fallback;
        desired=WIFI_PS_MIN_MODEM;
        if(!verify(desired))return false;
    }
    track(connected?profile(desired):RadioPowerState::Off,why);
    history.reason=why;
    return true;
}
// Admission already owns the transition lock. No UI calls or new leases here.
void demand(RadioJob job,RadioSession session){
    const auto* owner=performance_owner(job,session);
    // Discovery and monitoring may start the driver after admission.
    // Arduino reapplies its cached preference at STA_START.
    const auto mode=WiFi.getMode();
    if(mode==WIFI_OFF){
        observe_demand(owner || job!=RadioJob::None || session!=RadioSession::None,millis());
        full_startup=owner && session!=RadioSession::Panel;
        WiFi.setSleep(!full_startup);
        return;
    }
    const auto reason=session==RadioSession::Panel?RadioPowerReason::Panel:
        session!=RadioSession::None?RadioPowerReason::Session:
        job!=RadioJob::None?RadioPowerReason::Job:RadioPowerReason::Normal;
    apply(owner?RadioPowerAction::Performance:RadioPowerAction::Restore,reason);
}
bool idle_station(){
    bool promiscuous=false;
    return radio_mode_allows(RadioKind::Wifi) && !radio_manager_stats().suspended &&
        !radio_job_busy() && radio_session_active()==RadioSession::None &&
        !webpanel_is_running() && WiFi.getMode()==WIFI_STA && wifi_manager_connected() &&
        esp_wifi_get_promiscuous(&promiscuous)==0 && !promiscuous;
}
}

void radio_power_ble_tick(bool allow_saving){
    const auto now=millis();
    ble_link_tick(now,allow_saving && ble_policy.idle);
    ble_times.sample(now);
}
void radio_power_ble_pause_accounting(){ble_times.previous=RadioPowerState::Off;}
void radio_power_init(){
    ble_times=BleTimes{};
    ble_link_reset();
    // Arduino reapplies this cached default on every STA_START, including
    // stations created by temporary jobs after admission. Never start Wi-Fi here.
    if(WiFi.getMode()==WIFI_OFF)WiFi.setSleep(true);
    radio_set_demand_hook(demand);
}
void radio_power_wifi_stopped(){
    forget(RadioPowerReason::Disabled);
    wifi_manager_link_reset();
}

bool radio_power_ble_busy(){
    // Treat unknown GATT users as latency-sensitive. No stack teardown or
    // connection renegotiation behind an owner's back (including tether).
    if(ble_scan_active() || ble_stack_user_count()>1)return true;
    if(ble_link_active())return !ble_link_idle();
    if(ble_stack_user_count() || phone_link_connected())return true;
    if(mouse_hid_is_running())
        return mouse_hid_is_starting() || mouse_hid_is_stopping() || mouse_hid_linked();
    return bluetooth_manager_exclusive_active();
}

bool radio_power_request(RadioKind kind,RadioPowerAction action,RadioPowerReason why){
    if(kind==RadioKind::Bluetooth){
        if(action!=RadioPowerAction::Reduce && action!=RadioPowerAction::Restore)return false;
        const bool reduce=action==RadioPowerAction::Reduce;
        // Input can arrive every UI frame. Avoid driver queries on this path.
        if(!reduce && !ble_policy.idle && !ble_policy.demand && !radio_power_ble_busy())return true;
        const bool powered=radio_mode_allows(kind) && !radio_control_driver_busy() &&
            radio_control_powered(kind);
        const bool eligible=reduce && !radio_job_busy() && radio_session_active()==RadioSession::None &&
            !webpanel_is_running() && !radio_manager_stats().suspended;
        ble_policy.update(millis(),powered,powered && radio_power_ble_busy(),eligible);
        mouse_hid_idle(ble_policy.idle);
        return !reduce || ble_policy.idle;
    }
    // Other managers retain sole control until their own policies are enabled.
    if(kind!=RadioKind::Wifi || action==RadioPowerAction::Suspend)return false;
    if(radio_control_driver_busy())return false;
    RadioTransition lock;
    if(!lock)return false;
    if(action==RadioPowerAction::Reduce && !idle_station()){
        if(tracked==RadioPowerState::Reduced)apply(RadioPowerAction::Restore,RadioPowerReason::Normal);
        return false;
    }
    return apply(action,why);
}
RadioPowerStatus radio_power_status(RadioKind kind){
    RadioPowerStatus s;
    if(unsigned(kind)>=RADIO_KIND_COUNT)return s;
    if(kind==RadioKind::Bluetooth){
        s.normal_ms=ble_times.normal;s.performance_ms=ble_times.performance;s.reduced_ms=ble_times.saving;
    }
    s.mode=radio_mode(kind);
    s.powered=radio_control_powered(kind);
    s.state=s.powered?RadioPowerState::Active:RadioPowerState::Off;
    if((kind==RadioKind::Wifi || kind==RadioKind::Bluetooth) && radio_control_driver_busy()){
        s.state=RadioPowerState::Transition;s.actual="Unknown";
        return s;
    }
    switch(kind){
        case RadioKind::Wifi:{
            RadioTransition lock;
            if(!lock){s.state=RadioPowerState::Transition;s.actual="Unknown";break;}
            s.reason=s.mode==RadioMode::Off?RadioPowerReason::Disabled:history.reason;
            if(s.powered && s.mode!=RadioMode::Off && s.reason==RadioPowerReason::Disabled)
                s.reason=RadioPowerReason::Normal;
            s.last_wake=history.last_wake;
            s.last_error=history.last_error;
            s.last_demand=history.last_demand;
            s.retry_ms=wifi_manager_idle_retry_ms(millis());
            const bool station=WiFi.getMode()==WIFI_STA;
            s.connected=station && wifi_manager_connected();
            wifi_ps_type_t current=WIFI_PS_NONE;
            const bool read=station && esp_wifi_get_ps(&current)==0;
            if(station){
                s.requested=s.mode==RadioMode::Off?"Inactive":policy_name(target);
                s.actual=read?policy_name(current):"Unknown";
            }else if(s.powered)s.actual=s.requested="N/A";
            if(station && !read)s.state=RadioPowerState::Transition;
            else if(s.connected)s.state=profile(current);
            s.reductions=history.reductions;
            s.restores=history.restores;
            s.failures=history.failures;
            s.reconnects=wifi_manager_idle_retries();
            s.reduced_ms=history.reduced_ms;
            s.normal_ms=history.normal_ms;
            s.performance_ms=history.performance_ms;
            const auto now=millis();
            account(s,now);
            s.cooldown_ms=cooldown_left(now);
            s.fallback_ms=fallback_left(now);
            s.fallbacks=history.fallbacks;
            const auto job=radio_manager_stats().job;
            const auto session=radio_session_active();
            s.panel=webpanel_is_running() || session==RadioSession::Panel;
            s.session=session;
            s.job=job;
            if(s.panel)s.consumer="Panel";
            else if(job!=RadioJob::None)s.consumer=radio_job_name(job);
            else if(session!=RadioSession::None)s.consumer="Radio session";
            else if(s.powered)s.consumer=wifi_manager_connected()?"Station":"Wi-Fi";
            s.can_reduce=idle_station() && !s.cooldown_ms && !s.fallback_ms;
            break;
        }
        case RadioKind::Gps:
            s.owners=gps_manager_owners();
            if(gps_manager_power_stats().suspended){
                s.state=RadioPowerState::Suspended;
                s.consumer=gps_manager_power_stats().state;
                break;
            }
            if(gps_manager_power_stats().map_wait)s.consumer=gps_manager_power_stats().state;
            s.cooldown_ms=gps_manager_cooldown_remaining();
            if(s.cooldown_ms)s.consumer="GPS warm retention";
            for(unsigned i=0;i<unsigned(GpsClient::Count);++i)
                if(s.owners&(1u<<i)){s.consumer=gps_manager_client_name(GpsClient(i));break;}
            break;
        case RadioKind::Nfc:
            s.owners=unsigned(nfc_reader_owner());
            if(!s.powered && radio_control_nfc_saving() && s.mode!=RadioMode::Off &&
               s.mode==RadioMode::On)s.state=RadioPowerState::Suspended;
            switch(nfc_reader_owner()){
                case NfcOwner::Reader:s.consumer="NFC reader";break;
                case NfcOwner::Writer:s.consumer="NFC writer";break;
                case NfcOwner::Mifare:s.consumer="NFC MIFARE";break;
                case NfcOwner::Emulator:s.consumer="NFC emulator";break;
                case NfcOwner::Detector:s.consumer="NFC detection trial";break;
                default:if(s.powered)s.consumer="NFC";break;
            }
            break;
        case RadioKind::LoRa:
            if(s.powered)s.consumer=subghz_active()?subghz_owner_name():"LoRa";
            break;
        case RadioKind::Bluetooth:{
            s.reductions=ble_policy.entries;
            s.restores=ble_policy.restores;
            s.failures=mouse_hid_power_failures();
            if(!s.powered)break;
            const bool busy=radio_power_ble_busy();
            const bool mouse=mouse_hid_is_running();
            s.connected=mouse_hid_linked() || phone_link_connected() || ble_link_active() || smart_gatt_connected();
            s.consumer=mouse?"Mouse":smart_gatt_persistent()?"BLE Smart Link":smart_gatt_active()?"Smart Link setup":ble_scan_active()?"BLE scan":phone_link_connected()?"Phone":
                ble_stack_user_count()?"GATT":bluetooth_manager_exclusive_active()?"BLE peripheral":"Bluetooth";
            s.cooldown_ms=ble_policy.remaining(millis());
            s.can_reduce=!busy && !s.cooldown_ms && s.mode!=RadioMode::Off;
            s.state=busy?RadioPowerState::Performance:ble_policy.idle?RadioPowerState::Reduced:RadioPowerState::Active;
            s.requested=radio_power_state(s.state);
            if(ble_link_active()){
                const auto link=ble_link_stats();
                s.requested=ble_interval_name(link.requested);
                s.actual=ble_interval_name(link.applied);
                s.state=link.pending?RadioPowerState::Transition:
                    link.applied==BleInterval::Performance?RadioPowerState::Performance:
                    link.applied==BleInterval::Saving?RadioPowerState::Reduced:RadioPowerState::Active;
                break;
            }
            s.actual=s.connected?"Link protected":mouse?(mouse_hid_slow_advertising()?"Slow advertising":"Mouse"):
                busy?"Owner managed":"Controller on";
            break;
        }
        default:break;
    }
    return s;
}
const char* radio_power_reason(RadioPowerReason r){
    static const char* const names[]={"Normal","Idle","Input","Network job","Panel","Radio session","USB SD","Disabled","Link lost","Driver error","Cooldown","Fallback"};
    return names[unsigned(r)];
}
const char* radio_power_state(RadioPowerState s){
    static const char* const names[]={"Inactive","Normal","Power Saving","Suspended","Switching","Performance"};
    return names[unsigned(s)];
}
