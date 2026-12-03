#include "wifi_discovery_manager.h"
#include "radio_manager.h"
#include "wifi_beacon_manager.h"
#include "scan_radio.h"
#include "esp_now_link.h"
#include "psram_table.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <cstring>

namespace {
WifiDiscoveryState state=WifiDiscoveryState::Idle;
WifiDiscoveryNetwork* results=nullptr;
size_t count=0;
uint32_t started=0,total_observations=0;
bool powered_here=false, cancel_requested=false;

// Called under the transition lock by the UI task which owns the job.
// Stop the driver scan before deleting Arduino's result buffer.
void finish(WifiDiscoveryState next, bool cancel){
    if(cancel)esp_wifi_scan_stop();
    WiFi.scanDelete();
    if(powered_here && !WiFi.mode(WIFI_OFF)){
        radio_note_failure(RadioFailure::Driver,"Discovery radio release");
        next=WifiDiscoveryState::Failed;
    }
    powered_here=false;
    cancel_requested=false;
    state=next;
    radio_job_end(RadioJob::WifiDiscovery);
}
}

bool wifi_discovery_start(){
    if(state==WifiDiscoveryState::Running)return false;
    RadioTransition guard;
    if(!guard)return false;
    const auto mode=WiFi.getMode();
    bool promiscuous=false;
    if(mode!=WIFI_OFF)esp_wifi_get_promiscuous(&promiscuous);
    if((mode!=WIFI_OFF && mode!=WIFI_STA) || promiscuous ||
       wifi_beacon_active() || scan_radio_running() || esp_now_link_is_active()){
        radio_note_failure(RadioFailure::Busy,"Discovery radio already in use");
        return false;
    }
    if(!radio_job_begin(RadioJob::WifiDiscovery))return false;
    if(!ensure_psram_table(results,WIFI_DISCOVERY_CAPACITY,MemoryOwner::WiFi)){
        radio_note_failure(RadioFailure::LowMemory,"Discovery results");
        radio_job_end(RadioJob::WifiDiscovery);
        return false;
    }
    powered_here=mode==WIFI_OFF;
    if(powered_here && !WiFi.mode(WIFI_STA)){
        finish(WifiDiscoveryState::Failed,false);
        return false;
    }
    WiFi.scanDelete();
    // Passive scan: no probe requests, include hidden networks.
    if(WiFi.scanNetworks(true,true,true,120)==WIFI_SCAN_FAILED){
        finish(WifiDiscoveryState::Failed,true);
        return false;
    }
    count=0;
    cancel_requested=false;
    started=millis();
    state=WifiDiscoveryState::Running;
    return true;
}

void wifi_discovery_tick(){
    if(state!=WifiDiscoveryState::Running)return;
    RadioTransition guard;
    if(!guard)return;
    if(cancel_requested){finish(WifiDiscoveryState::Cancelled,true);return;}
    if(millis()-started>=WIFI_DISCOVERY_TIMEOUT_MS){
        radio_note_failure(RadioFailure::Driver,"Discovery timed out");
        finish(WifiDiscoveryState::Failed,true);
        return;
    }
    int n=WiFi.scanComplete();
    if(n==WIFI_SCAN_FAILED){finish(WifiDiscoveryState::Failed,true);return;}
    if(n<0)return;
    count=size_t(n)<WIFI_DISCOVERY_CAPACITY?size_t(n):WIFI_DISCOVERY_CAPACITY;
    for(size_t i=0;i<count;++i){
        auto& r=results[i];
        r={};
        std::strncpy(r.ssid,WiFi.SSID(i).c_str(),sizeof(r.ssid)-1);
        const auto* mac=WiFi.BSSID(i);
        if(mac)std::memcpy(r.bssid,mac,sizeof(r.bssid));
        r.rssi=WiFi.RSSI(i);
        r.channel=WiFi.channel(i);
        r.auth=uint8_t(WiFi.encryptionType(i));
        r.open=r.auth==WIFI_AUTH_OPEN;
    }
    total_observations+=count;
    finish(WifiDiscoveryState::Complete,false);
}
void wifi_discovery_stop(){
    if(state!=WifiDiscoveryState::Running)return;
    cancel_requested=true;
    RadioTransition guard;
    if(guard)finish(WifiDiscoveryState::Cancelled,true);
}
WifiDiscoveryState wifi_discovery_state(){return state;}
size_t wifi_discovery_count(){return count;}
const WifiDiscoveryNetwork* wifi_discovery_network(size_t i){return i<count?&results[i]:nullptr;}

uint32_t wifi_discovery_total_observations(){return total_observations;}
