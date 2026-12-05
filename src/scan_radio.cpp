#include "scan_radio.h"
#include "radio_manager.h"
#include "subghz_manager.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_bt.h>
#include "esp_now_link.h"
#include <atomic>

namespace {
constexpr uint32_t WIFI_SLICE_MS=2600, BLE_SLICE_MS=2400, SX_SLICE_MS=2500;
constexpr auto sx=SubGhzOwner::Observation;
std::atomic<wifi_beacon_cb_t> wifi_cb{nullptr};
std::atomic<ble_scan_cb_t> ble_cb{nullptr};
RadioSelection selected{};
RadioObservation observation{};
std::atomic<uint32_t> wifi_hits{0},ble_hits{0};
ScanRadioClient client=ScanRadioClient::Test;
bool running=false, stopping=false, wifi=true, lora=true;
uint32_t phase_ms=0, started_ms=0, duration_ms=SCAN_RADIO_SESSION_MS, sx_ms=0, sx_last=0;
void wifi_observe(const WifiBeacon* b){++wifi_hits;auto cb=wifi_cb.load();if(cb)cb(b);}
void ble_observe(esp_ble_gap_cb_param_t* b){
    if(b){++ble_hits;auto cb=ble_cb.load();if(cb)cb(b);}
}
bool sx_begin(){
    sx_last=0;
    return subghz_begin(sx,lora,selected.frequency,selected.sf,selected.bandwidth,
                       5,4.8f,10,156.2f,selected.gaussian,0,selected.sync)==0;
}
bool sx_sample(){
    if(!selected.lora&&!selected.fsk)return true;
    if(!subghz_owns(sx))return false;
    subghz_poll(sx);
    auto r=subghz_reading(sx);
    if(r.packets!=sx_last){
        if(lora){observation.lora+=r.packets-sx_last;observation.lora_rssi=r.rssi;observation.lora_snr=r.snr;}
        else{observation.fsk+=r.packets-sx_last;observation.fsk_rssi=r.rssi;}
        sx_last=r.packets;
    }
    return r.result==0;
}
// All callbacks belong exclusively to this session. The transition lock is held.
void release_session(){
    if(selected.wifi)wifi_beacon_remove(wifi_observe);
    if(selected.ble)ble_scan_remove(ble_observe);
    subghz_release(sx);
    wifi_cb=nullptr;ble_cb=nullptr;
    running=stopping=false;
    radio_session_end(RadioSession::Survey);
}
}
bool scan_radio_start(wifi_beacon_cb_t w,ble_scan_cb_t b){
    RadioSelection selection;selection.wifi=w!=nullptr;selection.ble=b!=nullptr;
    return scan_radio_start(selection,w,b,ScanRadioClient::Test);
}
bool scan_radio_start(const RadioSelection& selection,wifi_beacon_cb_t w,ble_scan_cb_t b,ScanRadioClient owner,uint32_t requested_ms){
    if(running||!selection.any())return false;
    if((selection.wifi&&!radio_mode_allows(RadioKind::Wifi))||(selection.ble&&!radio_mode_allows(RadioKind::Bluetooth))||
       ((selection.lora||selection.fsk)&&!radio_mode_allows(RadioKind::LoRa)))return false;
    RadioTransition guard;
    if(!guard||radio_job_busy())return false;
    if((selection.wifi||selection.ble)&&(wifi_beacon_active()||ble_scan_active()||
       esp_now_link_is_active()||WiFi.getMode()!=WIFI_OFF||
       esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE))return false;
    if((selection.lora||selection.fsk)&&subghz_busy(sx))return false;
    if(!radio_session_begin(RadioSession::Survey))return false;
    duration_ms=owner==ScanRadioClient::Survey && requested_ms>=SCAN_RADIO_SESSION_MS && requested_ms<=3600000 ? requested_ms : SCAN_RADIO_SESSION_MS;
    selected=selection;client=owner;wifi=selected.wifi;lora=selected.lora;
    wifi_cb=w;ble_cb=b;observation={};wifi_hits=0;ble_hits=0;
    if((selected.lora||selected.fsk)&&!sx_begin()){release_session();return false;}
    if((selected.wifi&&!wifi_beacon_add(wifi_observe))||
       (!selected.wifi&&selected.ble&&!ble_scan_add(ble_observe))){release_session();return false;}
    running=true;stopping=false;phase_ms=started_ms=sx_ms=millis();
    return true;
}
void scan_radio_stop(){
    if(!running)return;
    stopping=true;
    RadioTransition guard;
    if(guard)release_session();
}
void scan_radio_tick(){
    if(!running)return;
    const uint32_t now=millis();
    if(stopping||now-started_ms>=duration_ms){scan_radio_stop();return;}
    if(!sx_sample()){scan_radio_stop();return;}
    if(selected.lora&&selected.fsk&&now-sx_ms>=SX_SLICE_MS){
        lora=!lora;sx_ms=now;
        if(!sx_begin()){scan_radio_stop();return;}
    }
    if(!selected.wifi||!selected.ble)return;
    if(now-phase_ms<(wifi?WIFI_SLICE_MS:BLE_SLICE_MS))return;
    RadioTransition guard;
    if(!guard)return;
    bool ok;
    if(wifi){
        wifi_beacon_remove(wifi_observe);
        ok=!wifi_beacon_active()&&!ble_scan_active()&&WiFi.getMode()==WIFI_OFF&&esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE&&ble_scan_add(ble_observe);
    }else{
        ble_scan_remove(ble_observe);
        ok=!ble_scan_active()&&!wifi_beacon_active()&&WiFi.getMode()==WIFI_OFF&&esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE&&wifi_beacon_add(wifi_observe);
    }
    if(!ok){release_session();return;}
    wifi=!wifi;phase_ms=millis();
}
bool scan_radio_wifi_phase(){return wifi;}
bool scan_radio_running(){return running;}
bool scan_radio_uses(RadioKind k){return running&&(k==RadioKind::Wifi?selected.wifi:k==RadioKind::Bluetooth?selected.ble:selected.lora||selected.fsk);}
bool scan_radio_stopping(){return stopping;}
bool scan_radio_owned(ScanRadioClient who){return running&&client==who;}
RadioObservation scan_radio_observation(){auto r=observation;r.wifi=wifi_hits.load();r.ble=ble_hits.load();return r;}
const char* scan_radio_phase_name(){
    if(!running)return "Idle";
    if(stopping)return "Stopping";
    if(selected.wifi||selected.ble)return wifi?"WiFi":"BLE";
    return lora?"LoRa":"FSK";
}
