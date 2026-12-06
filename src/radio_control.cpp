#include "radio_control.h"
#include "bluetooth_manager.h"
#include "wifi_manager.h"
#include "wifi_beacon_manager.h"
#include "subghz_manager.h"
#include "meshtastic.h"
#include "pager.h"
#include "scan_radio.h"
#include "scan_engine.h"
#include "wardriver_screen.h"
#include "radio_analyze_screen.h"
#include "analyze_screen.h"
#include "bt_analyze_screen.h"
#include "waterfall_screen.h"
#include "ble_signatures.h"
#include "ble_pair_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "ble_spoof_screen.h"
#include "rid_spoof_screen.h"
#include "mouse_hid.h"
#include "phone_link.h"
#include "flipper.h"
#include "wifi_audit_screen.h"
#include "esp_now_link.h"
#include "webpanel.h"
#include "api_client.h"
#include "camera_screen.h"
#include "pingsweep.h"
#include "portscan.h"
#include "evil_portal.h"
#include "evil_twin.h"
#include "evil_twin_screen.h"
#include "handshake.h"
#include "deauther_screen.h"
#include "arp_mitm_screen.h"
#include "wpa3_sae_screen.h"
#include "adsb.h"
#include "assist_manager.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "band_scanner_screen.h"
#include "gps_manager.h"
#include "gps_screen.h"
#include "nfc_manager.h"
#include "mifare.h"
#include "spi_bus_manager.h"
#include <Arduino.h>
#include <Preferences.h>

namespace {
constexpr RadioKind kinds[]={RadioKind::Wifi,RadioKind::Bluetooth,RadioKind::LoRa,RadioKind::Gps,RadioKind::Nfc};
static_assert(sizeof(kinds)/sizeof(*kinds)==RADIO_KIND_COUNT,"mode inventory");
bool started=false;
bool recovery_hold[RADIO_KIND_COUNT]={};
bool draining[RADIO_KIND_COUNT]={};
bool attempted[RADIO_KIND_COUNT]={};
bool blocked[RADIO_KIND_COUNT]={};
bool release_wifi_idle=false,release_ble_idle=false;
uint32_t last_tick=0;
unsigned idx(RadioKind k){return static_cast<unsigned>(k);}
bool persist(){
    Preferences p;
    if(!p.begin("radio_modes",false))return false;
    uint8_t data[RADIO_KIND_COUNT];for(auto k:kinds)data[idx(k)]=static_cast<uint8_t>(radio_mode(k));
    bool ok=p.putBytes("modes",data,sizeof(data))==sizeof(data);p.end();return ok;
}
void stop_observation(RadioKind k){
    if(!scan_radio_uses(k))return;
    // A mixed-radio session has one owner; stop it as a unit.
    scan_engine_stop();wardriver_screen_stop();radio_analyze_screen_stop();scan_radio_stop();
}
void stop_consumers(RadioKind k){
    if(k==RadioKind::Bluetooth){
        stop_observation(k);bt_analyze_screen_stop();camera_screen_stop();
        ble_signatures_stop();ble_pair_screen_stop();drone_screen_stop();gatt_explorer_screen_stop();
        ble_spoof_screen_stop();rid_spoof_screen_stop();flipper_stop();
        phone_link_stop();mouse_hid_stop();
    }else if(k==RadioKind::Wifi){
        stop_observation(k);analyze_screen_stop();waterfall_screen_stop();
        wifi_discovery_stop();wifi_manager_cancel_connect();wifi_audit_screen_stop();
        esp_now_link_set_active(false);api_client_stop();webpanel_stop();camera_screen_stop();pingsweep_stop();portscan_stop();
        evil_twin_stop();evil_twin_screen_stop();handshake_stop();deauther_screen_stop();
        arp_mitm_screen_stop();wpa3_sae_screen_stop();adsb_stop();assist_cancel_all();wifi_beacon_stop_all();
    }else if(k==RadioKind::Gps){
        gps_screen_power_off();
    }else if(k==RadioKind::Nfc){
        // Do not cut the NFC rail while a worker still holds RFAL.
        mifare_dict_request_stop();
    }else if(k==RadioKind::LoRa){
        stop_observation(k);meshtastic_set_active(false);pager_stop();
        lora_radio_screen_stop();subghz_radio_screen_stop();band_scanner_screen_stop();
        subghz_release(SubGhzOwner::Observation);
        subghz_release(SubGhzOwner::Scanner);
        subghz_release(SubGhzOwner::LoRa);subghz_release(SubGhzOwner::SubGhz);
    }
}
bool idle_conflict(RadioKind k){
    if(k==RadioKind::Nfc&&!nfc_reader_powered()){
        const auto spi=spi_bus_stats();
        return spi.active||spi.waiters||spi.lifecycle;
    }
    if(k!=RadioKind::Wifi&&k!=RadioKind::Bluetooth)return false;
    if(radio_job_busy()||radio_session_active()!=RadioSession::None)return true;
    return k==RadioKind::Wifi?bluetooth_manager_powered():wifi_manager_powered();
}
void reconcile(RadioKind k){
    auto i=idx(k);auto mode=radio_mode(k);
    if(mode==RadioMode::Off){
        if(!draining[i])return;
        if(k==RadioKind::Wifi){
            // Workers own their job lease until bounded cleanup completes.
            if(radio_job_busy()||radio_session_active()!=RadioSession::None)return;
            wifi_manager_set_powered(false);
        }else if(k==RadioKind::Bluetooth){
            bluetooth_manager_drain();
        }else if(k==RadioKind::LoRa)sx1262_power_release_if_idle();
        else if(k==RadioKind::Gps){if(gps_manager_powered())gps_screen_power_off();}
        else if(k==RadioKind::Nfc){
            if(mifare_dict_running()){mifare_dict_request_stop();return;}
            if(nfc_reader_powered()||nfc_reader_owner()!=NfcOwner::None)nfc_reader_stop_all();
        }
        draining[i]=radio_control_powered(k);
        return;
    }
    if(recovery_hold[i])return;
    if(mode==RadioMode::OnDemand){
        if(k==RadioKind::Bluetooth&&release_ble_idle){
            bluetooth_manager_set_powered(false);release_ble_idle=bluetooth_manager_manual_powered();
        }
        if(k==RadioKind::LoRa)sx1262_power_release_if_idle();
        if(k==RadioKind::Wifi&&release_wifi_idle&&!radio_job_busy()&&radio_session_active()==RadioSession::None&&!wifi_beacon_active()){
            if(wifi_manager_connected()||!wifi_manager_powered()||wifi_manager_set_powered(false))release_wifi_idle=false;
        }
        return;
    }
    bool conflict=idle_conflict(k);
    if(conflict){blocked[i]=true;return;}
    if(blocked[i]){blocked[i]=false;attempted[i]=false;}
    if(k==RadioKind::Bluetooth && (bluetooth_manager_manual_powered()||bluetooth_manager_exclusive_active()))return;
    if(k==RadioKind::Gps&&gps_manager_has_owner(GpsClient::Manual)){attempted[i]=false;return;}
    if(k==RadioKind::Nfc&&nfc_reader_manual_powered()){attempted[i]=false;return;}
    if((k==RadioKind::Wifi||k==RadioKind::LoRa)&&radio_control_powered(k)){attempted[i]=false;return;}
    // Do not repeatedly retry a driver/low-RAM failure every UI tick. A new
    // selection or a cleared ownership conflict permits another attempt.
    if(attempted[i])return;
    attempted[i]=true;
    bool ok=false;
    switch(k){
        case RadioKind::Wifi:ok=wifi_manager_set_powered(true);break;
        case RadioKind::Bluetooth:ok=bluetooth_manager_set_powered(true);break;
        case RadioKind::LoRa:ok=sx1262_power_acquire();break;
        case RadioKind::Gps:ok=gps_manager_acquire(GpsClient::Manual);break;
        case RadioKind::Nfc:ok=nfc_reader_set_powered(true);break;
        default:break;
    }
    if(ok)attempted[i]=false;
}
}
void radio_control_load(){
    Preferences p;uint8_t data[RADIO_KIND_COUNT]={};
    if(p.begin("radio_modes",true)){
        // Legacy records contain exactly three modes. New peripherals default
        // to On-Demand without altering the saved WiFi/BLE/SX1262 preferences.
        size_t size=p.getBytesLength("modes");
        if(size==3||size==sizeof(data))p.getBytes("modes",data,size);
        p.end();
    }
    for(auto k:kinds){auto v=data[idx(k)];radio_set_mode_policy(k,v<=static_cast<uint8_t>(RadioMode::Off)?static_cast<RadioMode>(v):RadioMode::OnDemand);}
}
void radio_control_begin(bool recovery){
    started=true;
    for(auto k:kinds){
        auto i=idx(k);recovery_hold[i]=recovery;attempted[i]=blocked[i]=false;
        draining[i]=radio_mode(k)==RadioMode::Off;
        // No consumers have started when called at boot.
        reconcile(k);
    }
}
bool radio_control_set_mode(RadioKind k,RadioMode mode){
    if(idx(k)>=RADIO_KIND_COUNT||static_cast<unsigned>(mode)>static_cast<unsigned>(RadioMode::Off)||radio_manager_stats().suspended)return false;
    auto i=idx(k);
    if(draining[i]&&mode!=RadioMode::Off&&radio_control_powered(k))return false;
    auto old=radio_mode(k);
    // Commit the preference, then perform hardware work. Roll back on NVS failure.
    radio_set_mode_policy(k,mode);
    if(!persist()){radio_set_mode_policy(k,old);return false;}
    recovery_hold[i]=attempted[i]=blocked[i]=false;
    draining[i]=mode==RadioMode::Off;
    if(k==RadioKind::Wifi)release_wifi_idle=mode==RadioMode::OnDemand&&old==RadioMode::On;
    if(k==RadioKind::Bluetooth)release_ble_idle=mode==RadioMode::OnDemand&&old==RadioMode::On;
    if(mode==RadioMode::Off)stop_consumers(k);
    if(mode==RadioMode::OnDemand){
        if(k==RadioKind::Gps)gps_manager_release(GpsClient::Manual);
        if(k==RadioKind::Nfc)nfc_reader_release_manual();
    }

    reconcile(k);return true;
}
void radio_control_tick(){
    if(!started||radio_manager_stats().suspended)return;
    if(millis()-last_tick<500)return;
    last_tick=millis();
    for(auto k:kinds)reconcile(k);
}
bool radio_control_powered(RadioKind k){
    switch(k){
        case RadioKind::Wifi:return wifi_manager_powered();
        case RadioKind::Bluetooth:return bluetooth_manager_powered();
        case RadioKind::LoRa:return sx1262_powered();
        case RadioKind::Gps:return gps_manager_powered();
        case RadioKind::Nfc:return nfc_reader_powered();
        default:return false;
    }return false;
}
const char* radio_control_status(RadioKind k){
    if(radio_control_powered(k))return radio_mode(k)==RadioMode::Off?"Radio: ON (stopping)":"Radio: ON";
    return radio_mode(k)==RadioMode::On?"Radio: OFF (unavailable)":"Radio: OFF";
}
RadioMode radio_control_next(RadioMode m){
    switch(m){case RadioMode::OnDemand:return RadioMode::On;case RadioMode::On:return RadioMode::Off;default:return RadioMode::OnDemand;}
}
