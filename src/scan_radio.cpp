#include "scan_radio.h"
#include "radio_manager.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_bt.h>
#include "esp_now_link.h"

namespace {
constexpr uint32_t WIFI_SLICE_MS=2600, BLE_SLICE_MS=2400;
wifi_beacon_cb_t wifi_cb=nullptr;
ble_scan_cb_t ble_cb=nullptr;
bool running=false, stopping=false, wifi=true;
uint32_t phase_ms=0, started_ms=0;

// Called with the shared recursive transition lock held. Both callbacks
// belong exclusively to this session; never remove another tool's consumer.
void release_session(){
    if(wifi_cb) wifi_beacon_remove(wifi_cb);
    if(ble_cb) ble_scan_remove(ble_cb);
    wifi_cb=nullptr;ble_cb=nullptr;
    running=stopping=false;
    radio_session_end(RadioSession::Survey);
}
}
bool scan_radio_start(wifi_beacon_cb_t w,ble_scan_cb_t b){
    if(running||(!w&&!b))return false;
    RadioTransition guard;
    if(!guard||radio_job_busy()||wifi_beacon_active()||ble_scan_active()||esp_now_link_is_active()||
       WiFi.getMode()!=WIFI_OFF||esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)return false;
    // Acquire only our own callback; do not enter a phantom WiFi phase.
    if(!radio_session_begin(RadioSession::Survey))return false;
    if(w ? !wifi_beacon_add(w) : !ble_scan_add(b)){radio_session_end(RadioSession::Survey);return false;}
    wifi_cb=w;ble_cb=b;running=true;stopping=false;wifi=w!=nullptr;
    phase_ms=started_ms=millis();
    return true;
}
void scan_radio_stop(){
    if(!running)return;
    // Latch before trying the transition. If the lock is busy the next
    // scheduler tick retries cleanup, never starts another radio slice.
    stopping=true;
    RadioTransition guard;
    if(guard)release_session();
}
void scan_radio_tick(){
    if(!running)return;
    const uint32_t now=millis();
    if(stopping||now-started_ms>=SCAN_RADIO_SESSION_MS){scan_radio_stop();return;}
    if(!wifi_cb||!ble_cb)return; // a bounded single-radio survey
    if(now-phase_ms<(wifi?WIFI_SLICE_MS:BLE_SLICE_MS))return;
    RadioTransition guard;
    if(!guard)return;
    bool ok;
    if(wifi){
        wifi_beacon_remove(wifi_cb);
        ok=!wifi_beacon_active()&&!ble_scan_active()&&WiFi.getMode()==WIFI_OFF&&esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE&&ble_scan_add(ble_cb);
    }else{
        ble_scan_remove(ble_cb);
        ok=!ble_scan_active()&&!wifi_beacon_active()&&WiFi.getMode()==WIFI_OFF&&esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE&&wifi_beacon_add(wifi_cb);
    }
    // Failure or another owner: end the session, don't thrash indefinitely.
    if(!ok){release_session();return;}
    wifi=!wifi;phase_ms=millis();
}
bool scan_radio_wifi_phase(){return wifi;}
bool scan_radio_running(){return running;}
bool scan_radio_stopping(){return stopping;}
