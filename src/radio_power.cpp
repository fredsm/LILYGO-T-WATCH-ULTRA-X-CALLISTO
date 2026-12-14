#include "radio_power.h"
#include "radio_control.h"
#include "gps_manager.h"
#include "nfc_manager.h"
#include "subghz_manager.h"
#include "bluetooth_manager.h"
#include "wifi_manager.h"
#include "webpanel.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <atomic>

namespace {
// All driver and counter changes are serialized by RadioTransition. The atomic
// fast path avoids taking that lock on every awake UI iteration.
std::atomic<bool> managed{false};
wifi_ps_type_t original=WIFI_PS_NONE,applied=WIFI_PS_NONE;
RadioPowerStatus history;
bool reduced=false;
uint32_t since=0;

void leave_reduced(RadioPowerReason why){
    if(!reduced)return;
    history.reduced_ms+=uint32_t(millis()-since);
    history.last_wake=why;
    ++history.restores;
    reduced=false;
}
void forget(RadioPowerReason why){
    leave_reduced(why);
    history.reason=why;
    managed=false;
}
bool failure(){
    ++history.failures;
    history.reason=RadioPowerReason::Driver;
    radio_note_failure(RadioFailure::Driver,"Wi-Fi modem policy");
    return false;
}
bool apply(RadioPowerAction action,RadioPowerReason why){
    const bool restore=action==RadioPowerAction::Restore;
    if(restore && !managed)return true;
    if(!radio_mode_allows(RadioKind::Wifi)){
        forget(RadioPowerReason::Disabled);
        return restore;
    }
    if(WiFi.getMode()!=WIFI_STA){
        forget(RadioPowerReason::Normal);
        return action!=RadioPowerAction::Reduce;
    }
    if(!wifi_manager_connected()){
        action=RadioPowerAction::Restore;
        why=RadioPowerReason::LostLink;
        if(!managed)return true;
    }
    wifi_ps_type_t current;
    if(esp_wifi_get_ps(&current)!=0)return failure();
    // A driver owner may have deliberately changed its own policy.
    if(managed && current!=applied)forget(why);
    if(!managed){
        if(action==RadioPowerAction::Restore)return true;
        original=current;
    }
    const bool idle=action==RadioPowerAction::Reduce;
    const auto desired=idle?(original==WIFI_PS_MAX_MODEM?original:WIFI_PS_MIN_MODEM):
        action==RadioPowerAction::Performance?WIFI_PS_NONE:original;
    if(current!=desired && esp_wifi_set_ps(desired)!=0)return failure();
    applied=desired;
    managed=action!=RadioPowerAction::Restore;
    if(idle && !reduced){
        since=millis();
        reduced=true;
        ++history.reductions;
    }else if(!idle)leave_reduced(why);
    history.reason=why;
    return true;
}
// Admission already owns the transition lock. No UI calls or new leases here.
void demand(RadioJob job,RadioSession session){
    if(!managed)return;
    apply(RadioPowerAction::Performance,job!=RadioJob::None?RadioPowerReason::Job:
          session==RadioSession::Panel?RadioPowerReason::Panel:RadioPowerReason::Session);
}
bool idle_station(){
    bool promiscuous=false;
    return radio_mode_allows(RadioKind::Wifi) && !radio_manager_stats().suspended &&
        !radio_job_busy() && radio_session_active()==RadioSession::None &&
        !webpanel_is_running() && WiFi.getMode()==WIFI_STA && wifi_manager_connected() &&
        esp_wifi_get_promiscuous(&promiscuous)==0 && !promiscuous;
}
}

void radio_power_init(){radio_set_demand_hook(demand);}
void radio_power_wifi_stopped(){
    forget(RadioPowerReason::Disabled);
    wifi_manager_link_reset();
}

bool radio_power_request(RadioKind kind,RadioPowerAction action,RadioPowerReason why){
    // Other managers retain sole control until their own policies are enabled.
    if(kind!=RadioKind::Wifi || action==RadioPowerAction::Suspend)return false;
    if(action==RadioPowerAction::Restore && !managed)return true;
    if(radio_control_driver_busy())return false;
    RadioTransition lock;
    if(!lock)return false;
    if(action==RadioPowerAction::Reduce && !idle_station())return false;
    if(action==RadioPowerAction::Performance && !managed && !radio_mode_allows(kind))return true;
    return apply(action,why);
}
RadioPowerStatus radio_power_status(RadioKind kind){
    RadioPowerStatus s;
    if(unsigned(kind)>=RADIO_KIND_COUNT)return s;
    s.mode=radio_mode(kind);
    s.powered=radio_control_powered(kind);
    s.state=s.powered?RadioPowerState::Active:RadioPowerState::Off;
    if((kind==RadioKind::Wifi || kind==RadioKind::Bluetooth) && radio_control_driver_busy()){
        s.state=RadioPowerState::Transition;
        return s;
    }
    switch(kind){
        case RadioKind::Wifi:{
            RadioTransition lock;
            if(!lock){s.state=RadioPowerState::Transition;break;}
            s.reason=s.mode==RadioMode::Off?RadioPowerReason::Disabled:history.reason;
            if(s.powered && s.mode!=RadioMode::Off && s.reason==RadioPowerReason::Disabled)
                s.reason=RadioPowerReason::Normal;
            s.last_wake=history.last_wake;
            s.reductions=history.reductions;
            s.restores=history.restores;
            s.failures=history.failures;
            s.reconnects=wifi_manager_idle_retries();
            s.reduced_ms=history.reduced_ms+(reduced?uint32_t(millis()-since):0);
            if(reduced && s.powered)s.state=RadioPowerState::Reduced;
            const auto job=radio_manager_stats().job;
            const auto session=radio_session_active();
            s.panel=webpanel_is_running() || session==RadioSession::Panel;
            s.session=session;
            s.job=job;
            if(s.panel)s.consumer="Panel";
            else if(job!=RadioJob::None)s.consumer=radio_job_name(job);
            else if(session!=RadioSession::None)s.consumer="Radio session";
            else if(s.powered)s.consumer=wifi_manager_connected()?"Station":"Wi-Fi";
            s.can_reduce=idle_station();
            break;
        }
        case RadioKind::Gps:
            s.owners=gps_manager_owners();
            for(unsigned i=0;i<unsigned(GpsClient::Count);++i)
                if(s.owners&(1u<<i)){s.consumer=gps_manager_client_name(GpsClient(i));break;}
            break;
        case RadioKind::Nfc:
            s.owners=unsigned(nfc_reader_owner());
            switch(nfc_reader_owner()){
                case NfcOwner::Reader:s.consumer="NFC reader";break;
                case NfcOwner::Writer:s.consumer="NFC writer";break;
                case NfcOwner::Mifare:s.consumer="NFC MIFARE";break;
                case NfcOwner::Emulator:s.consumer="NFC emulator";break;
                default:if(s.powered)s.consumer="NFC";break;
            }
            break;
        case RadioKind::LoRa:
            if(s.powered)s.consumer=subghz_active()?subghz_owner_name():"LoRa";
            break;
        case RadioKind::Bluetooth:
            if(s.powered)s.consumer=bluetooth_manager_exclusive_active()?"Bluetooth session":"Bluetooth";
            break;
        default:break;
    }
    return s;
}
const char* radio_power_reason(RadioPowerReason r){
    static const char* const names[]={"Normal","Idle","Input","Network job","Panel","Radio session","USB SD","Disabled","Link lost","Driver error"};
    return names[unsigned(r)];
}
const char* radio_power_state(RadioPowerState s){
    static const char* const names[]={"Inactive","Normal","Power Saving","Inactive","Switching"};
    return names[unsigned(s)];
}
