#include "diagnostic_log.h"
#include "radio_control.h"
#include "radio_power.h"
#include "ble_link_power.h"
#include "bluetooth_manager.h"
#include "ble_gatt_inspector.h"
#include "ble_smart_link_gatt.h"
#include "ble_smart_link_manager.h"
#include "connectivity_manager.h"
#include "bluetooth_screen.h"
#include "wifi_manager.h"
#include "wifi_creds.h"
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
#include "location_manager.h"
#include "gps_screen.h"
#include "nfc_manager.h"
#include "mifare.h"
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "task_policy.h"
#include "memory_manager.h"
#include <atomic>
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>

namespace {
constexpr RadioKind kinds[]={RadioKind::Wifi,RadioKind::Bluetooth,RadioKind::LoRa,RadioKind::Gps,RadioKind::Nfc};
static_assert(sizeof(kinds)/sizeof(*kinds)==RADIO_KIND_COUNT,"mode inventory");
IdleRadioStats idle_stats;
uint32_t idle_since[RADIO_KIND_COUNT]{},idle_sample_at=0;
uint8_t idle_candidates=0;
bool started=false;
bool nfc_saving=false, nfc_policy_changed=false;
bool recovery_hold[RADIO_KIND_COUNT]={};
bool draining[RADIO_KIND_COUNT]={};
bool queued[RADIO_KIND_COUNT]={},stop_pending[RADIO_KIND_COUNT]={};
bool release_peripheral[RADIO_KIND_COUNT]={};
bool booting=false;
bool usb_lora_was_on=false,usb_nfc_was_manual=false;
// One transient worker, no persistent stack or queue. Only controller
// lifecycle calls run here; screen/consumer cleanup remains on the UI owner.
enum class DriverOp:uint8_t { WifiOn,WifiOff,WifiIdle,BleIdle,BleOn,BleOff,BleAuto };
enum class DriverState:uint8_t { Idle,Working,Ready };
std::atomic<DriverState> driver_state{DriverState::Idle};
DriverOp driver_op=DriverOp::WifiOff;
bool driver_ok=false;
bool wifi_before=false,ble_before=false;
RadioKind driver_kind=RadioKind::Wifi;
constexpr uint32_t driver_stack=6144;
bool execute_driver(DriverOp op){
    switch(op){
        case DriverOp::WifiOn:return wifi_manager_apply_idle_power(true);
        case DriverOp::BleIdle:return bluetooth_manager_release_unclaimed();
        case DriverOp::WifiIdle:{
            if(wifi_creds_autoconnect_enabled())return false;
            RadioTransition lock;
            if(!lock || radio_mode(RadioKind::Wifi)!=RadioMode::Auto ||
               WiFi.getMode()!=WIFI_STA || wifi_beacon_active() ||
               wifi_manager_connected() || webpanel_is_running() || radio_manager_stats().suspended ||
               radio_job_busy() || radio_session_active()!=RadioSession::None)return false;
            return wifi_manager_apply_idle_power(false);
        }
        case DriverOp::WifiOff:return wifi_manager_apply_idle_power(false);
        case DriverOp::BleOn:return bluetooth_manager_set_powered(true);
        case DriverOp::BleAuto:return bluetooth_manager_release_manual();
        case DriverOp::BleOff:bluetooth_manager_drain();return !bluetooth_manager_powered();
    }
    return false;
}
#ifndef TWATCH_SIMULATOR
void driver_task(void*){
    tw_memory::stack_enter(MemoryOwner::Other,driver_stack);
    driver_ok=execute_driver(driver_op);
    tw_memory::stack_leave(MemoryOwner::Other,driver_stack);
    driver_state.store(DriverState::Ready,std::memory_order_release);
    vTaskDelete(nullptr);
}
#endif
bool dispatch_driver(RadioKind kind,DriverOp op){
    if(booting)return execute_driver(op);
    if(driver_state.load(std::memory_order_acquire)!=DriverState::Idle)return false;
    wifi_before=wifi_manager_powered();ble_before=bluetooth_manager_powered();
    driver_op=op;driver_kind=kind;
    driver_state.store(DriverState::Working,std::memory_order_release);
#ifndef TWATCH_SIMULATOR
    if(watch_tasks::start_background(driver_task,"radio_mode",driver_stack,nullptr)!=pdPASS){
        driver_state.store(DriverState::Idle,std::memory_order_release);
        radio_note_failure(RadioFailure::LowMemory,"radio transition worker");
        return false;
    }
#endif
    return true;
}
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
        if(ble_signatures_monitoring())ble_signatures_stop();ble_pair_screen_stop();drone_screen_stop();gatt_explorer_screen_stop();
        ble_spoof_screen_stop();rid_spoof_screen_stop();flipper_stop();
        phone_link_stop();smart_gatt_stop();mouse_hid_stop();
    }else if(k==RadioKind::Wifi){
        stop_observation(k);analyze_screen_stop();waterfall_screen_stop();
        wifi_discovery_stop();wifi_manager_cancel_connect();wifi_audit_screen_stop();
        esp_now_link_set_active(false);api_client_stop();if(webpanel_is_running())webpanel_stop();camera_screen_stop();pingsweep_stop();portscan_stop();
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
    if(radio_usb_spi_paused()&&(k==RadioKind::LoRa||k==RadioKind::Nfc))return;
    if((k==RadioKind::LoRa||k==RadioKind::Nfc||k==RadioKind::Gps)&&!i2c_bus_ready(0x34))return;
    if(mode==RadioMode::Off){
        if(!draining[i])return;
        // Never enter an RFAL/SX1262 lifecycle call while another SPI user
        // owns the shared bus. Retry on a later UI pass instead.
        if(k==RadioKind::Nfc&&mifare_dict_running()){mifare_dict_request_stop();return;}
        if((k==RadioKind::LoRa&&!spi_bus_ui_ready(SpiClient::LoRa))||
           (k==RadioKind::Nfc&&!spi_bus_ui_ready(SpiClient::Nfc)))return;
        if(stop_pending[i]){stop_pending[i]=false;stop_consumers(k);}
        if(k==RadioKind::Wifi){
            // Workers own their job lease until bounded cleanup completes.
            if(radio_job_busy()||radio_session_active()!=RadioSession::None)return;
            if(wifi_manager_powered()){dispatch_driver(k,DriverOp::WifiOff);if(!booting)return;}
        }else if(k==RadioKind::Bluetooth){
            if(bluetooth_manager_exclusive_active()||ble_smart_link_owned())return;
            if(bluetooth_manager_powered()){dispatch_driver(k,DriverOp::BleOff);if(!booting)return;}
        }else if(k==RadioKind::LoRa)sx1262_power_release_if_idle();
        else if(k==RadioKind::Gps){if(gps_manager_powered())gps_screen_power_off();}
        else if(k==RadioKind::Nfc){
            if(mifare_dict_running()){mifare_dict_request_stop();return;}
            if(nfc_reader_powered()||nfc_reader_owner()!=NfcOwner::None)nfc_reader_stop_all();
        }
        draining[i]=radio_control_powered(k);
        return;
    }
    if(k==RadioKind::Nfc && nfc_saving){
        if(!mifare_dict_running() && spi_bus_ui_ready(SpiClient::Nfc)){
            nfc_reader_suspend_idle();
            release_peripheral[i]=false;
        }
        return;
    }
    if(recovery_hold[i])return;
    if(mode==RadioMode::Auto){
        if(k==RadioKind::Bluetooth&&release_ble_idle){
            if(dispatch_driver(k,DriverOp::BleAuto)&&booting)release_ble_idle=bluetooth_manager_manual_powered();
        }
        if(k==RadioKind::LoRa&&spi_bus_ui_ready(SpiClient::LoRa))sx1262_power_release_if_idle();
        if(k==RadioKind::Gps&&release_peripheral[i]){gps_manager_release(GpsClient::Manual);release_peripheral[i]=false;}
        if(k==RadioKind::Nfc&&release_peripheral[i]&&spi_bus_ui_ready(SpiClient::Nfc)){nfc_reader_release_manual();release_peripheral[i]=false;}
        if(k==RadioKind::Wifi&&release_wifi_idle&&!radio_job_busy()&&radio_session_active()==RadioSession::None&&!wifi_beacon_active()){
            if(wifi_manager_connected()||!wifi_manager_powered())release_wifi_idle=false;
            else if(dispatch_driver(k,DriverOp::WifiOff)&&booting)release_wifi_idle=false;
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
        case RadioKind::Wifi:ok=dispatch_driver(k,DriverOp::WifiOn);break;
        case RadioKind::Bluetooth:ok=dispatch_driver(k,DriverOp::BleOn);break;
        case RadioKind::LoRa:ok=sx1262_power_acquire();break;
        case RadioKind::Gps:ok=gps_manager_acquire(GpsClient::Manual);break;
        case RadioKind::Nfc:ok=nfc_reader_set_powered(true);break;
        default:break;
    }
    if(ok&&(booting||(k!=RadioKind::Wifi&&k!=RadioKind::Bluetooth)))attempted[i]=false;
}
}
void radio_control_load(){
    Preferences p;uint8_t data[RADIO_KIND_COUNT]={};
    if(p.begin("radio_modes",true)){
        // Legacy records contain exactly three modes. New peripherals default
        // to Auto without altering the saved WiFi/BLE/SX1262 preferences.
        size_t size=p.getBytesLength("modes");
        if(size==3||size==sizeof(data))p.getBytes("modes",data,size);
        p.end();
    }
    for(auto k:kinds){auto v=data[idx(k)];radio_set_mode_policy(k,v<=static_cast<uint8_t>(RadioMode::Off)?static_cast<RadioMode>(v):RadioMode::Auto);}
}
bool radio_control_nfc_saving(){return nfc_saving;}
void radio_control_nfc_idle(bool saving){
    if(nfc_saving==saving)return;
    nfc_saving=saving;
    const auto i=idx(RadioKind::Nfc);
    if(radio_mode(RadioKind::Nfc)==RadioMode::Off)return;
    attempted[i]=false;
    // A power transition must never prevent the user from selecting Off.
    nfc_policy_changed=true;
}
void radio_control_begin(bool recovery){
    nfc_saving=nfc_policy_changed=false;
    idle_stats=IdleRadioStats{};radio_control_idle_reset();
    started=true;booting=true;release_wifi_idle=release_ble_idle=false;last_tick=millis();
    for(auto k:kinds){
        auto i=idx(k);recovery_hold[i]=recovery;attempted[i]=blocked[i]=false;
        draining[i]=radio_mode(k)==RadioMode::Off;queued[i]=stop_pending[i]=release_peripheral[i]=false;
        // No consumers have started when called at boot.
        reconcile(k);
    }
    booting=false;
}
bool radio_control_set_mode(RadioKind k,RadioMode mode){
    if(idx(k)>=RADIO_KIND_COUNT||static_cast<unsigned>(mode)>static_cast<unsigned>(RadioMode::Off)||radio_manager_stats().suspended)return false;
    auto i=idx(k);
    if(queued[i]||stop_pending[i]||draining[i]||release_peripheral[i]||
       (driver_state.load(std::memory_order_acquire)!=DriverState::Idle&&driver_kind==k))return false;
    auto old=radio_mode(k);
    // Commit the preference, then perform hardware work. Roll back on NVS failure.
    radio_set_mode_policy(k,mode);
    if(!persist()){radio_set_mode_policy(k,old);return false;}
    if(k==RadioKind::Nfc&&mode==RadioMode::Off)nfc_detection_revoke();
    static constexpr ToolId sources[]={ToolId::Wifi,ToolId::Bluetooth,ToolId::Lora,ToolId::Gps,ToolId::Nfc};
    static_assert(sizeof(sources)/sizeof(*sources)==RADIO_KIND_COUNT,"Update radio logging");
    CALLISTO_LOG(sources[i], Info, ModeChanged);
    recovery_hold[i]=attempted[i]=blocked[i]=false;
    draining[i]=stop_pending[i]=mode==RadioMode::Off;
    queued[i]=true;
    if(k==RadioKind::Wifi)release_wifi_idle=mode==RadioMode::Auto&&old==RadioMode::On;
    if(k==RadioKind::Bluetooth)release_ble_idle=mode==RadioMode::Auto&&old==RadioMode::On;
    release_peripheral[i]=mode==RadioMode::Auto&&(k==RadioKind::Gps||k==RadioKind::Nfc);
    // Admission is already updated and persisted. No hardware calls in
    // LVGL callbacks (or Panel request dispatch).
    return true;
}
bool radio_control_usb_pause(){
    if(radio_usb_spi_paused())return false;
    // A bounded experimental detector must yield to USB handover.
    if(nfc_detection_revoke())nfc_reader_tick();
    // Never interrupt a transmitting/receiving owner or a live NFC writer.
    if(subghz_busy()||scan_radio_uses(RadioKind::LoRa)||
       nfc_reader_owner()!=NfcOwner::None||mifare_dict_running()||
       radio_control_pending(RadioKind::LoRa)||radio_control_pending(RadioKind::Nfc)||
       !spi_bus_ui_ready(SpiClient::LoRa)||!i2c_bus_ready(0x34))return false;
    usb_lora_was_on=sx1262_powered();
    usb_nfc_was_manual=nfc_reader_manual_powered();
    if(nfc_reader_powered()&&!nfc_reader_set_powered(false))return false;
    if(usb_lora_was_on)sx1262_power_boot_off();
    if(sx1262_powered()){
        if(usb_nfc_was_manual)nfc_reader_set_powered(true);
        return false;
    }
    radio_set_usb_spi_paused(true);
    return true;
}
void radio_control_usb_resume(){
    if(!radio_usb_spi_paused())return;
    radio_set_usb_spi_paused(false);
    attempted[idx(RadioKind::LoRa)]=attempted[idx(RadioKind::Nfc)]=false;
    if(usb_lora_was_on&&radio_mode_allows(RadioKind::LoRa))sx1262_power_acquire();
    if(usb_nfc_was_manual&&radio_mode_allows(RadioKind::Nfc))nfc_reader_set_powered(true);
    usb_lora_was_on=usb_nfc_was_manual=false;
}
IdleRadioStats radio_control_idle_stats(){return idle_stats;}
void radio_control_idle_reset(){
    idle_candidates=idle_stats.current=0;
}
void radio_control_idle_sample(uint32_t now,bool allow_ble_release,bool nfc_on,bool lora_on){
    if(!started || radio_control_driver_busy() || radio_manager_stats().suspended ||
       radio_job_busy() || radio_session_active()!=RadioSession::None || webpanel_is_running()){
        radio_control_idle_reset();return;
    }
    if(uint32_t(now-idle_sample_at)>1500)radio_control_idle_reset();
    idle_sample_at=now;
    uint8_t candidates=0, sustained=0;
    for(auto k:kinds){
        const unsigned i=idx(k);
        if(radio_mode(k)!=RadioMode::Auto || radio_control_pending(k) || recovery_hold[i])continue;
        bool unused=false;
        switch(k){
            case RadioKind::Wifi:unused=wifi_manager_unused_station() && !wifi_beacon_active();break;
            case RadioKind::Bluetooth:
                unused=bluetooth_manager_unclaimed() && !ble_link_active() && !radio_power_ble_busy();
                break;
            case RadioKind::Gps:unused=gps_manager_unclaimed();break;
            case RadioKind::Nfc:
                unused=nfc_on && !nfc_reader_manual_powered() &&
                    nfc_reader_owner()==NfcOwner::None && !mifare_dict_running();break;
            case RadioKind::LoRa:unused=lora_on && !subghz_busy();break;
            default:break;
        }
        if(!unused)continue;
        const uint8_t bit=1u<<i;
        candidates|=bit;
        if(!(idle_candidates&bit))idle_since[i]=now;
        if(uint32_t(now-idle_since[i])>=15000)sustained|=bit;
    }
    if(sustained & ~idle_stats.current){++idle_stats.episodes;idle_stats.last=sustained;}
    idle_candidates=candidates;idle_stats.current=sustained;
    const unsigned bt=idx(RadioKind::Bluetooth);
    if(allow_ble_release && (sustained&(1u<<bt)) && uint32_t(now-idle_since[bt])>=30000 &&
       !wifi_manager_powered()){
        // Defer teardown to the existing worker. Recheck all manager leases
        // under RadioTransition there, including any acquired after dispatch.
        idle_since[bt]=now;
        idle_candidates&=~(1u<<bt);
        if(!dispatch_driver(RadioKind::Bluetooth,DriverOp::BleIdle))++idle_stats.skipped;
    }
}

bool radio_control_release_idle_wifi(){
    if(!started || radio_mode(RadioKind::Wifi)!=RadioMode::Auto ||
       radio_control_pending(RadioKind::Wifi) || radio_control_driver_busy() ||
       radio_job_busy() || radio_session_active()!=RadioSession::None ||
       webpanel_is_running() || wifi_beacon_active() || wifi_manager_connected())return false;
    if(dispatch_driver(RadioKind::Wifi,DriverOp::WifiIdle))return true;
    ++idle_stats.skipped;return false;
}
bool radio_control_driver_busy(){return driver_state.load(std::memory_order_acquire)==DriverState::Working;}
bool radio_control_pending(RadioKind k){
    auto i=idx(k);if(i>=RADIO_KIND_COUNT)return false;
    return queued[i]||draining[i]||release_peripheral[i]||
        (driver_state.load(std::memory_order_acquire)!=DriverState::Idle&&driver_kind==k);
}
void radio_control_tick(){
    location::tick();
    gps_manager_tick();
    if(!started)return;
    if(radio_manager_stats().suspended){connectivity_manager_tick();return;}
#ifdef TWATCH_SIMULATOR
    // Run at the same deferred boundary, not in the click/selection handler.
    if(driver_state.load(std::memory_order_acquire)==DriverState::Working){
        driver_ok=execute_driver(driver_op);
        driver_state.store(DriverState::Ready,std::memory_order_release);
    }
#endif
    const auto state=driver_state.load(std::memory_order_acquire);
    if(state==DriverState::Working)return;
    bluetooth_manager_tick();
    ble_inspect_tick();
    smart_link_manager_tick(bluetooth_screen_pairing_allowed(),bluetooth_screen_setup_visible());
    connectivity_manager_tick();
    bool completed=state==DriverState::Ready;
    if(completed){
        auto i=idx(driver_kind);
        if(driver_op==DriverOp::WifiIdle || driver_op==DriverOp::BleIdle){
            if(driver_ok)++idle_stats.released;
            else ++idle_stats.skipped;
        }
        if(driver_ok){
            if(driver_op==DriverOp::BleAuto)release_ble_idle=false;
            if(driver_op==DriverOp::WifiOff)release_wifi_idle=false;
            if(radio_mode(driver_kind)==RadioMode::Off)draining[i]=radio_control_powered(driver_kind);
            attempted[i]=false;
        }
        driver_state.store(DriverState::Idle,std::memory_order_release);
    }
    bool changed=nfc_policy_changed;for(auto k:kinds)changed|=queued[idx(k)];
    if(!changed&&!completed&&millis()-last_tick<500)return;
    // A failed driver call gets a bounded retry interval, not a tight loop.
    if(completed&&!driver_ok&&!changed&&millis()-last_tick<500)return;
    last_tick=millis();
    for(auto k:kinds){
        if(k==RadioKind::Nfc)nfc_policy_changed=false;
        queued[idx(k)]=false;
        reconcile(k);
        if(driver_state.load(std::memory_order_acquire)!=DriverState::Idle)break;
    }
}
bool radio_control_powered(RadioKind k){
    // Never query a controller while the worker is inside its driver locks.
    // Display the last confirmed hardware status until the result arrives.
    if(radio_control_driver_busy()){
        if(k==RadioKind::Wifi)return wifi_before;
        if(k==RadioKind::Bluetooth)return ble_before;
    }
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
    if(radio_usb_spi_paused()&&(k==RadioKind::LoRa||k==RadioKind::Nfc))return "Radio: USB SD paused";
    if(radio_control_pending(k))return radio_control_powered(k)?"Radio: ON (switching)":"Radio: OFF (switching)";
    if(radio_control_powered(k))return radio_mode(k)==RadioMode::Off?"Radio: ON (stopping)":"Radio: ON";
    if(k==RadioKind::Gps && gps_manager_power_stats().suspended && radio_mode(k)!=RadioMode::Off)return "Radio: OFF (Smart Power)";
    if(k==RadioKind::Nfc && nfc_saving && radio_mode(k)!=RadioMode::Off)return "Radio: OFF (Smart Power)";
    return radio_mode(k)==RadioMode::On?"Radio: OFF (unavailable)":"Radio: OFF";
}
RadioMode radio_control_next(RadioMode m){
    switch(m){case RadioMode::Auto:return RadioMode::On;case RadioMode::On:return RadioMode::Off;default:return RadioMode::Auto;}
}
