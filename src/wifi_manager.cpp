#include "wifi_manager.h"
#include "radio_manager.h"
#include "radio_power.h"
#include "radio_control.h"
#include "wifi_creds.h"
#include "encryption_manager.h"
#include "vault_manager.h"
#include "tool_policy.h"
#include <esp_bt.h>
#include "wifi_beacon_manager.h"
#include "scan_radio.h"
#include "esp_now_link.h"
#include "psram_table.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <cstring>
#include <atomic>

namespace {
WifiDiscoveryState state=WifiDiscoveryState::Idle;
WifiDiscoveryNetwork* results=nullptr;
size_t count=0;
uint32_t started=0;
bool powered_here=false, cancel_requested=false;

// Called under the transition lock by the UI task which owns the job.
// Stop the driver scan before deleting Arduino's result buffer.
void finish(WifiDiscoveryState next, bool cancel){
    if(cancel)esp_wifi_scan_stop();
    WiFi.scanDelete();
    if(powered_here && radio_mode(RadioKind::Wifi)!=RadioMode::Off && !WiFi.mode(WIFI_OFF)){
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
    if(powered_here)radio_power_request(RadioKind::Wifi,RadioPowerAction::Performance,RadioPowerReason::Job);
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

namespace {
WifiConnectionState connection=WifiConnectionState::Idle;
uint32_t connect_started=0;
char connect_ssid[33]={},connect_password[64]={};
bool remember_connection=false;
void erase_pending(){memset(connect_ssid,0,sizeof(connect_ssid));encryption::clear(connect_password,sizeof(connect_password));remember_connection=false;}
void finish_connect(WifiConnectionState next,bool disconnect){
    if(disconnect&&radio_mode(RadioKind::Wifi)!=RadioMode::Off){WiFi.disconnect(false,false);WiFi.mode(WIFI_OFF);}
    erase_pending();connection=next;radio_job_end(RadioJob::WifiConnect);
}
}
bool wifi_manager_powered(){return WiFi.getMode()!=WIFI_MODE_NULL;}
bool wifi_manager_connected(){return WiFi.status()==WL_CONNECTED;}
// Driver-only lifecycle path. The UI owner cancels discovery/connection
// jobs before dispatch; no LVGL objects or UI-owned job state are changed here.
bool wifi_manager_apply_idle_power(bool on){
    RadioTransition lock;if(!lock)return false;
    if(radio_job_busy()||radio_session_active()!=RadioSession::None){
        radio_note_failure(RadioFailure::Busy,"Wi-Fi power");return false;
    }
    if(on){
        if(!radio_mode_allows(RadioKind::Wifi))return false;
        if(wifi_manager_powered())return true;
        return radio_action_allowed(RadioAction::WifiUp,false,esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)&&WiFi.mode(WIFI_STA);
    }
    if(!wifi_manager_powered())return true;
    // disconnect(true) already changes interface mode in Arduino; issuing
    // another OFF immediately can re-enter its teardown. One mode change.
    WiFi.setAutoReconnect(false);
    const bool stopped=WiFi.mode(WIFI_OFF)&&!wifi_manager_powered();
#ifdef TWATCH_SIMULATOR
    if(stopped)radio_power_wifi_stopped(); // hardware uses the SDK stop wrapper
#endif
    return stopped;
}
bool wifi_manager_set_powered(bool on){
    if(!on)wifi_manager_cancel_idle_retry();
    if(!on&&state==WifiDiscoveryState::Running)wifi_discovery_stop();
    if(!on&&connection==WifiConnectionState::Connecting)wifi_manager_cancel_connect();
    bool ok=wifi_manager_apply_idle_power(on);
    if(!on&&ok)connection=WifiConnectionState::Idle;
    return ok;
}
bool wifi_manager_connect(const char* ssid,const char* password,bool remember){
    if(!ssid||!ssid[0]||strlen(ssid)>32||(password&&strlen(password)>63))return false;
    RadioTransition lock;
    if(!lock||connection==WifiConnectionState::Connecting||radio_job_busy()||radio_session_active()!=RadioSession::None)return false;
    auto mode=WiFi.getMode();bool promiscuous=false;
    if(mode!=WIFI_OFF)esp_wifi_get_promiscuous(&promiscuous);
    if((mode!=WIFI_OFF&&mode!=WIFI_STA)||promiscuous||wifi_beacon_active()||scan_radio_running()||esp_now_link_is_active())return false;
    if(!radio_job_begin(RadioJob::WifiConnect))return false;
    wifi_manager_cancel_idle_retry();
    if(!radio_action_allowed(RadioAction::WifiUp,mode!=WIFI_OFF,esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)||!WiFi.mode(WIFI_STA)){
        radio_job_end(RadioJob::WifiConnect);return false;
    }
    // A successful status for a previous network must not satisfy this request.
    WiFi.disconnect(false,false);
    strncpy(connect_ssid,ssid,sizeof(connect_ssid)-1);
    if(password)strncpy(connect_password,password,sizeof(connect_password)-1);
    remember_connection=remember;connect_started=millis();connection=WifiConnectionState::Connecting;
    if(connect_password[0])WiFi.begin(connect_ssid,connect_password);else WiFi.begin(connect_ssid);
    return true;
}
void wifi_manager_cancel_connect(){
    if(connection!=WifiConnectionState::Connecting)return;
    RadioTransition lock;if(lock)finish_connect(WifiConnectionState::Idle,true);
}
WifiConnectionState wifi_manager_connection_state(){
    if(connection==WifiConnectionState::Connecting)return connection;
    if(wifi_manager_connected())return WifiConnectionState::Connected;
    return connection==WifiConnectionState::Failed?connection:WifiConnectionState::Idle;
}
void wifi_manager_tick(){
    static bool vault_was_locked=false;
    const bool vault_locked=vault::configured()&&vault::state()==vault::State::Locked;
    if(vault_locked&&!vault_was_locked){
        wifi_manager_cancel_idle_retry();
        WiFi.setAutoReconnect(false);
    }
    vault_was_locked=vault_locked;
    wifi_discovery_tick();
    if(connection!=WifiConnectionState::Connecting)return;
    RadioTransition lock;if(!lock)return;
    if(wifi_manager_connected()&&WiFi.SSID()==String(connect_ssid)){
        if(remember_connection)wifi_creds_save(connect_ssid,connect_password);
        finish_connect(WifiConnectionState::Connected,false);
    }else if(millis()-connect_started>=15000)finish_connect(WifiConnectionState::Failed,true);
}

namespace {
// No credentials or SSID are cached here. The saved-network opt-in and
// driver auto-reconnect flag must both be present before taking ownership.
std::atomic<uint32_t> link_generation{0};
// Temporary workers can reuse a pending link under RadioTransition.
std::atomic<uint32_t> idle_generation{0};
std::atomic<bool> retry_owned{false};
bool checked_auto=false,auto_enabled=false;
bool unused_station=false;
uint32_t unused_since=0;
bool link_lost=false;
uint32_t retry_at=0, retry_count=0, retry_delay=0;
constexpr uint32_t initial_delay=15000, maximum_delay=300000;
}
void wifi_manager_close_temporary(WifiTemporaryLease& lease){
    if(lease.job==RadioJob::None)return;
    if(lease.connected_here){WiFi.disconnect(false,false);}
    if(lease.powered_here&&radio_mode(RadioKind::Wifi)!=RadioMode::On)WiFi.mode(WIFI_OFF);
    radio_job_end(lease.job);lease=WifiTemporaryLease{};
}
WifiTemporaryResult wifi_manager_open_temporary(RadioJob job,WifiTemporaryLease& lease,bool existing_only){
    if(lease.job!=RadioJob::None)return WifiTemporaryResult::Busy;
    if(!radio_mode_allows(RadioKind::Wifi)||!tool_policy_enabled("WiFi"))return WifiTemporaryResult::Disabled;
    if(!radio_job_begin(job))return WifiTemporaryResult::Busy;
    lease.job=job;
    auto fail=[&](WifiTemporaryResult result){wifi_manager_close_temporary(lease);return result;};
    auto mode=WiFi.getMode();bool promiscuous=false;
    if(mode!=WIFI_OFF)esp_wifi_get_promiscuous(&promiscuous);
    if((mode!=WIFI_OFF&&mode!=WIFI_STA)||promiscuous||wifi_beacon_active()||scan_radio_running()||esp_now_link_is_active())return fail(WifiTemporaryResult::Busy);
    if(wifi_manager_connected()&&mode==WIFI_STA)return WifiTemporaryResult::Connected;
    if(existing_only)return fail(WifiTemporaryResult::Busy);
    char ssid[33]{};
    // Do not replace a reconnecting user's station with a temporary profile.
    // A successful recovery belongs to the station and survives lease close.
    if(mode==WIFI_STA && retry_owned && idle_generation.load()==link_generation.load()){
        RadioTransition lock;
        if(!lock || !retry_owned || idle_generation.load()!=link_generation.load() ||
           radio_manager_stats().suspended || !radio_mode_allows(RadioKind::Wifi) ||
           (vault::configured() && vault::state()==vault::State::Locked))
            return fail(WifiTemporaryResult::Busy);
        if(!wifi_manager_connected() && esp_wifi_connect()!=0)
            return fail(WifiTemporaryResult::Busy);
    }else{
        char password[64]{};
        const bool have=wifi_creds_preferred_for_manager(ssid,sizeof(ssid),password,sizeof(password));
        if(!have){encryption::clear(password,sizeof(password));return fail(WifiTemporaryResult::NoCredentials);}
        bool started=false;
        {
            RadioTransition lock;
            if(lock&&!radio_manager_stats().suspended&&radio_mode_allows(RadioKind::Wifi)&&
               radio_action_allowed(RadioAction::WifiUp,mode!=WIFI_OFF,esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)){
                lease.powered_here=mode==WIFI_OFF;
                if(WiFi.mode(WIFI_STA)){
                    wifi_manager_link_reset();
                    lease.connected_here=true;WiFi.setAutoReconnect(false);
                    if(password[0])WiFi.begin(ssid,password);else WiFi.begin(ssid);
                    started=true;
                }
            }
        }
        encryption::clear(password,sizeof(password));
        if(!started)return fail(WifiTemporaryResult::Disabled);
    }
    const uint32_t start=millis();
    while(!wifi_manager_connected()&&!radio_manager_stats().suspended&&radio_mode_allows(RadioKind::Wifi)&&uint32_t(millis()-start)<6000){
#ifdef TWATCH_SIMULATOR
        break;
#else
        delay(120);
#endif
    }
    if(!radio_mode_allows(RadioKind::Wifi)||radio_manager_stats().suspended)return fail(WifiTemporaryResult::Disabled);
    if(!wifi_manager_connected() || (lease.connected_here && !(WiFi.SSID()==String(ssid))))
        return fail(WifiTemporaryResult::Timeout);
    radio_power_request(RadioKind::Wifi,RadioPowerAction::Restore,RadioPowerReason::Job);
    return WifiTemporaryResult::Connected;
}

void wifi_manager_link_reset(){++link_generation;}
uint32_t wifi_manager_idle_retries(){return retry_count;}
uint32_t wifi_manager_idle_retry_ms(uint32_t now){
    if(!retry_owned || !link_lost || idle_generation.load()!=link_generation.load())return UINT32_MAX;
    return int32_t(retry_at-now)>0?retry_at-now:0;
}
void wifi_manager_cancel_idle_retry(){
    retry_owned=link_lost=checked_auto=unused_station=false;
}
bool wifi_manager_unused_station(){
    return unused_station && !retry_owned && !auto_enabled &&
        idle_generation.load()==link_generation.load() && connection!=WifiConnectionState::Connecting &&
        WiFi.getMode()==WIFI_STA && !wifi_manager_connected();
}
void wifi_manager_idle_link(bool idle,uint32_t now){
    if(!idle && !retry_owned){checked_auto=unused_station=false;return;}
    if(radio_control_driver_busy())return;
    if(idle && (!checked_auto || idle_generation.load()!=link_generation.load())){
        auto_enabled=wifi_creds_autoconnect_enabled();
        checked_auto=true;
    }
    RadioTransition lock;
    if(!lock)return;
    const auto generation=link_generation.load();
    if(idle_generation!=generation){
        wifi_manager_cancel_idle_retry();
        idle_generation=generation;
        if(idle)checked_auto=true;
    }
    if(!radio_mode_allows(RadioKind::Wifi) || WiFi.getMode()!=WIFI_STA){
        wifi_manager_cancel_idle_retry();
        return;
    }
    const bool locked=vault::configured() && vault::state()==vault::State::Locked;
    if(retry_owned && (locked || !tool_policy_enabled("WiFi"))){
        wifi_manager_cancel_idle_retry();
        return;
    }
    // A borrower can be active on the exact tick that would hand reconnect
    // back to Arduino. Keep the deadline until the borrower has finished.
    if(radio_job_busy() || radio_session_active()!=RadioSession::None ||
       radio_manager_stats().suspended || connection==WifiConnectionState::Connecting)return;
    if(!idle){
        if(retry_owned && auto_enabled){
            // A loss can occur between the last idle sample and wake. Replaying
            // the flag alone cannot restart a connection already lost.
            if(!wifi_manager_connected()){
                if(link_lost && retry_delay==0 && int32_t(now-retry_at)<0)return;
                if(esp_wifi_connect()!=0){
                    radio_note_failure(RadioFailure::Driver,"Wake Wi-Fi reconnect");
                    link_lost=true;
                    retry_delay=0;
                    retry_at=now+initial_delay;
                    return;
                }
            }
            WiFi.setAutoReconnect(true);
        }
        wifi_manager_cancel_idle_retry();
        return;
    }
    if(wifi_manager_connected()){
        link_lost=unused_station=false;
        if(auto_enabled && !locked && !retry_owned && WiFi.getAutoReconnect() && tool_policy_enabled("WiFi"))
            retry_owned=WiFi.setAutoReconnect(false);
        return;
    }
    if(!retry_owned){
        // A disconnected Auto station with no automatic link to maintain
        // should not indefinitely veto CPU sleep. Never tear down a live link.
        if(radio_mode(RadioKind::Wifi)!=RadioMode::Auto || auto_enabled){
            unused_station=false;
            return;
        }
        if(!unused_station){unused_station=true;unused_since=now;}
        else if(uint32_t(now-unused_since)>=30000 && radio_control_release_idle_wifi())
            wifi_manager_cancel_idle_retry();
        return;
    }
    if(!link_lost){
        link_lost=true;
        retry_delay=initial_delay;
        retry_at=now+retry_delay;
        return;
    }
    if(int32_t(now-retry_at)<0)return;
    if(!retry_delay)retry_delay=initial_delay;
    // Reuse the currently configured station through the guarded driver.
    // Do not open a new network, read passwords or wait for association.
    ++retry_count;
    if(esp_wifi_connect()!=0)radio_note_failure(RadioFailure::Driver,"Idle Wi-Fi reconnect");
    retry_delay=retry_delay>=maximum_delay/2?maximum_delay:retry_delay*2;
    retry_at=now+retry_delay;
}
