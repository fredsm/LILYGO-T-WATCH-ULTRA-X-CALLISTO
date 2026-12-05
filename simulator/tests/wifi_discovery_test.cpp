#include "../../src/wifi_manager.h"
#include "../../src/wifi_audit.h"
#include "../../src/scan_radio.h"
#include "../../src/esp_now_link.h"
#include "../../src/radio_manager.h"
#include "../../src/wifi_beacon_manager.h"
#include "../../src/sim/mock/WiFi.h"
#include "../../src/sim/mock/esp_wifi.h"
#include <cstdlib>
#include <cstring>
#include <thread>
#include <atomic>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
static void observer(const WifiBeacon*){}
int main(){
    WifiDiscoveryNetwork a{},b{};
    std::strcpy(a.ssid,"Example");std::strcpy(b.ssid,"Example");
    b.bssid[5]=1;b.auth=1;
    CHECK(wifi_audit_security_conflict(a,b));
    a.auth=1;CHECK(!wifi_audit_security_conflict(a,b));
    a.auth=0;b.bssid[5]=0;CHECK(!wifi_audit_security_conflict(a,b));
    a.ssid[0]=0;b.bssid[5]=1;CHECK(!wifi_audit_security_conflict(a,b));
    CHECK(wifi_audit_set_groups(0));CHECK(!wifi_audit_signature_selected("IP Camera"));
    CHECK(wifi_audit_set_groups(WIFI_SIGNATURE_GROUP_ALL));CHECK(wifi_audit_signature_selected("IP Camera"));
    lv_init();
    radio_manager_init();
    WiFi.mode(WIFI_OFF);
    WiFi.scan_result=1;
    CHECK(wifi_discovery_start() && WiFi.scan_passive);
    CHECK(WiFi.getMode()==WIFI_STA && radio_job_busy());
    CHECK(!wifi_discovery_start());
    CHECK(!radio_job_begin(RadioJob::Weather));
    wifi_discovery_tick();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Complete);
    CHECK(wifi_discovery_count()==1 && wifi_discovery_network(0));
    CHECK(std::strcmp(wifi_discovery_network(0)->ssid,"SIM")==0);
    CHECK(!wifi_discovery_network(1) && WiFi.getMode()==WIFI_OFF && !radio_job_busy());

    WiFi.mode(WIFI_STA);
    WiFi.begin("Existing network");
    CHECK(wifi_discovery_start());
    wifi_discovery_tick();
    CHECK(WiFi.getMode()==WIFI_STA && WiFi.status()==WL_CONNECTED);
    WiFi.disconnect();
    WiFi.mode(WIFI_OFF);

    WiFi.scan_result=-1;
    CHECK(wifi_discovery_start());
    wifi_discovery_tick();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Running);
    wifi_discovery_stop();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Cancelled && !radio_job_busy());
    CHECK(WiFi.getMode()==WIFI_OFF);
    CHECK(wifi_discovery_start());
    // A busy transition must latch cancellation and retry, not lose the stop.
    std::atomic<bool> held{false},release{false};
    std::thread blocker([&]{
        RadioTransition guard;CHECK(guard);held=true;
        while(!release)std::this_thread::yield();
    });
    while(!held)std::this_thread::yield();
    wifi_discovery_stop();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Running);
    release=true;blocker.join();
    wifi_discovery_tick();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Cancelled && !radio_job_busy());
    CHECK(WiFi.getMode()==WIFI_OFF);
    CHECK(wifi_discovery_start());
    lv_tick_inc(WIFI_DISCOVERY_TIMEOUT_MS);
    wifi_discovery_tick();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Failed && !radio_job_busy());
    CHECK(WiFi.getMode()==WIFI_OFF);
    WiFi.scan_result=WIFI_SCAN_FAILED;
    CHECK(!wifi_discovery_start() && !radio_job_busy() && WiFi.getMode()==WIFI_OFF);

    WiFi.scan_result=1;
    CHECK(wifi_beacon_add(observer));
    CHECK(!wifi_discovery_start());
    wifi_beacon_remove(observer);
    WiFi.mode(WIFI_STA);
    esp_wifi_set_promiscuous(true);
    CHECK(!wifi_discovery_start());
    esp_wifi_set_promiscuous(false);
    WiFi.mode(WIFI_MODE_AP);
    CHECK(!wifi_discovery_start());
    WiFi.mode(WIFI_OFF);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    CHECK(!wifi_discovery_start());
    radio_job_end(RadioJob::TimeSync);
    CHECK(wifi_discovery_start());
    wifi_discovery_tick();
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Complete);
    CHECK(scan_radio_start(observer,nullptr));
    CHECK(radio_session_active()==RadioSession::Survey);
    CHECK(!radio_job_begin(RadioJob::Weather));
    CHECK(!esp_now_link_set_active(true));
    scan_radio_stop();
    CHECK(radio_session_active()==RadioSession::None);
    CHECK(esp_now_link_set_active(true));
    CHECK(!wifi_discovery_start()&&!radio_job_begin(RadioJob::Weather));
    CHECK(esp_now_link_set_active(false));
    CHECK(radio_session_active()==RadioSession::None);
    CHECK(wifi_manager_set_powered(true)&&wifi_manager_powered());
    CHECK(!radio_job_busy()&&wifi_discovery_state()!=WifiDiscoveryState::Running);
    CHECK(wifi_manager_connect("Lab network","test-pass",false));
    CHECK(wifi_manager_connection_state()==WifiConnectionState::Connecting&&radio_job_busy());
    wifi_manager_tick();CHECK(wifi_manager_connected()&&wifi_manager_connection_state()==WifiConnectionState::Connected&&!radio_job_busy());
    CHECK(wifi_manager_set_powered(false)&&!wifi_manager_powered());
    CHECK(wifi_manager_connect("Timeout",nullptr,false));WiFi.connected=false;
    lv_tick_inc(15001);wifi_manager_tick();CHECK(wifi_manager_connection_state()==WifiConnectionState::Failed&&!wifi_manager_powered()&&!radio_job_busy());
    CHECK(wifi_manager_connect("Cancel",nullptr,false));wifi_manager_cancel_connect();
    CHECK(!wifi_manager_powered()&&!radio_job_busy());
}
