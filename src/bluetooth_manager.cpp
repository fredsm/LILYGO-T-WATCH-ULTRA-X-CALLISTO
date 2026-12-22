#include "memory_manager.h"
#include "radio_manager.h"
#include "bluetooth_manager.h"
#include "ble_nimble_host.h"
#include "wifi_beacon_manager.h"
#include "tool_queue.h"
#include "esp_bt.h"
#include "esp_wifi.h"
#include <WiFi.h>
#include <atomic>
#include <cstring>

namespace {
constexpr unsigned capacity=4, queue_capacity=64, dispatch_budget=16;
ble_scan_cb_t consumers[capacity]{};
std::atomic<int> count{0},holds{0};
std::atomic<bool> manual{false},smart_link{false},scan_paused{false};
BleSmartLinkYield yield_link=nullptr;
bool restore_pending=false;
uint32_t restore_at=0;
std::atomic<BleOwner> exclusive{BleOwner::None};
bool exclusive_closing=false;
uint32_t exclusive_retry_at=0;
std::atomic<uint32_t> epoch{0},generation{0};
struct PendingReport {BleAdvertisement report;uint32_t generation,observed_ms;};
ToolQueue<PendingReport> reports;
std::atomic<uint32_t> accepted{0},dropped{0},delivered{0},scan_starts{0},scan_failures{0},expired{0};
uint32_t retry_at=0;
unsigned retry_count=0;
uint32_t stop_retry_at=0;
int users(){return count+holds+(manual?1:0)+(exclusive!=BleOwner::None?1:0)+(smart_link?1:0);}
bool is_advertiser(BleOwner owner){return owner==BleOwner::TestAdvertisement||owner==BleOwner::RemoteIdTest;}
void receive(const BleAdvertisement& report){
    if(!count||scan_paused||!radio_mode_allows(RadioKind::Bluetooth))return;
    const PendingReport entry{report,generation.load(),millis()};
    if(reports.send(entry))++accepted;else ++dropped;
}
void invalidate(){
    ++generation;
    reports.reset();
}
void heap_snapshot(const char* phase){
#ifndef TWATCH_SIMULATOR
    constexpr auto caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    Serial.printf("[BLE NimBLE] %s free=%u largest=%u\n",phase,
        (unsigned)heap_caps_get_free_size(caps),(unsigned)heap_caps_get_largest_free_block(caps));
#else
    (void)phase;
#endif
}
bool stack_up(bool restore=false){
    if(!radio_mode_allows(RadioKind::Bluetooth)){
        radio_note_failure(RadioFailure::Disabled,"BLE startup");return false;
    }
    if(radio_job_busy()||radio_session_active()==RadioSession::ESPNow){
        radio_note_failure(RadioFailure::Busy,"BLE startup");return false;
    }
    if(radio_manager_stats().suspended){
        radio_note_failure(RadioFailure::Suspended,"BLE startup");return false;
    }
    if(ble_host_ready())return true;
    if(users()&&!restore) {radio_note_failure(RadioFailure::Driver,"NimBLE host not synchronized");return false;}
    if(WiFi.getMode()!=WIFI_OFF && (radio_mode(RadioKind::Wifi)==RadioMode::On||
       WiFi.status()==WL_CONNECTED||wifi_beacon_active())){
        radio_note_failure(RadioFailure::OtherRadio,"WiFi owned");return false;
    }
    if(WiFi.getMode()!=WIFI_OFF&&!WiFi.mode(WIFI_OFF)){
        radio_note_failure(RadioFailure::Driver,"WiFi.mode(OFF)");return false;
    }
#ifndef TWATCH_SIMULATOR
    wifi_mode_t mode;
    if(esp_wifi_get_mode(&mode)==ESP_OK){
        esp_wifi_stop();
        if(esp_wifi_deinit()!=ESP_OK)return false;
        delay(80);
    }
#endif
    if(!tw_memory::radio_ready()){
        radio_note_failure(RadioFailure::LowMemory,"BLE 40 KB heap guard");return false;
    }
    heap_snapshot("before start");
    const bool ok=ble_host_start(receive);
    heap_snapshot(ok?"host ready":"start failed");
    return ok;
}
bool stop_stack(){
    const bool ok=ble_host_stop();
    if(ok)heap_snapshot("host stopped");
    return ok;
}
bool start_scan(){
    if(ble_host_scanning())return true;
    if(ble_host_scan_start()){++scan_starts;retry_count=0;return true;}
    ++scan_failures;
    return false;
}
void clear_claims(){
    manual=false;holds=0;++epoch;count=0;
    for(auto& cb:consumers)cb=nullptr;
    invalidate();reports.close();retry_count=0;
}
}

bool bluetooth_manager_exclusive_active(){return exclusive!=BleOwner::None;}
BleOwner ble_exclusive_owner(){return exclusive.load();}
bool bluetooth_manager_manual_powered(){return manual;}
bool bluetooth_manager_powered(){return esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE;}
bool bluetooth_manager_ready(){return ble_host_ready();}
bool bluetooth_manager_address(uint8_t address[6]){
    RadioTransition lock;return lock&&ble_host_address(address);
}
bool bluetooth_manager_set_powered(bool on){
    RadioTransition lock;if(!lock)return false;
    if(on){
        if(!stack_up())return false;
        manual=true;return true;
    }
    manual=false;
    if(!users()&&bluetooth_manager_powered())stop_stack();
    return !bluetooth_manager_powered();
}
bool bluetooth_manager_unclaimed(){return !users()&&bluetooth_manager_powered();}
bool bluetooth_manager_release_unclaimed(){
    RadioTransition lock;
    if(!lock||radio_mode(RadioKind::Bluetooth)!=RadioMode::Auto||
       radio_job_busy()||radio_session_active()!=RadioSession::None||
       radio_manager_stats().suspended||WiFi.getMode()!=WIFI_OFF||
       !bluetooth_manager_unclaimed())return false;
    return stop_stack();
}
bool bluetooth_manager_release_manual(){
    RadioTransition lock;if(!lock)return false;
    bluetooth_manager_set_powered(false);
    return !manual&&(users()>0||!bluetooth_manager_powered());
}
bool ble_scan_add(ble_scan_cb_t cb){
    RadioTransition lock;
    if(!lock||!cb||!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended)return false;
    if(bluetooth_manager_exclusive_active()){radio_note_failure(RadioFailure::Busy,"BLE exclusive owner");return false;}
    for(int i=0;i<count;++i)if(consumers[i]==cb)return true;
    if(count>=int(capacity))return false;
    const bool first=count==0;
    if(first&&!reports.open(queue_capacity,MemoryOwner::Bluetooth)){
        radio_note_failure(RadioFailure::LowMemory,"NimBLE scan queue");return false;
    }
    if(!stack_up()){
        if(first)reports.close();
        return false;
    }
    invalidate();
    consumers[count]=cb;++count;
    if(first&&!start_scan()){
        consumers[--count]=nullptr;invalidate();reports.close();
        if(!users())stop_stack();
        return false;
    }
    if(first)heap_snapshot("scan ready");
#ifdef TWATCH_SIMULATOR
    ble_host_sim_sample();
#endif
    return true;
}
void ble_scan_remove(ble_scan_cb_t cb){
    RadioTransition lock;if(!lock)return;
    for(int i=0;i<count;++i){
        if(consumers[i]!=cb)continue;
        for(int j=i;j<count-1;++j)consumers[j]=consumers[j+1];
        consumers[--count]=nullptr;invalidate();
        if(!count){
            reports.close();retry_count=0;
            if(!users()&&radio_mode_allows(RadioKind::Bluetooth))stop_stack();
            else {
                ble_host_scan_stop();
                stop_retry_at=millis()+1000;
                heap_snapshot("last scanner released");
            }
        }
        return;
    }
}
bool ble_scan_active(){return count>0;}
bool ble_scan_confirmed(){return ble_host_scanning();}
int ble_scan_consumer_count(){return count;}
int ble_stack_user_count(){return holds+(smart_link?1:0);}
uint32_t ble_stack_epoch(){return epoch;}
bool ble_stack_acquire(){
    RadioTransition lock;
    if(!lock||bluetooth_manager_exclusive_active()||!stack_up())return false;
    ++holds;return true;
}
void ble_stack_release(){
    RadioTransition lock;
    if(!lock||!holds)return;
    if(--holds==0&&!smart_link)++epoch;
    if(!users()&&radio_mode_allows(RadioKind::Bluetooth))stop_stack();
}
bool ble_smart_link_owned(){return smart_link;}
bool ble_smart_link_acquire(BleSmartLinkYield yield){
    RadioTransition lock;
    if(!lock||!yield||smart_link||exclusive!=BleOwner::None||holds||
       restore_pending||WiFi.getMode()!=WIFI_OFF||radio_session_active()!=RadioSession::None)return false;
    if(!stack_up())return false;
    if(ble_host_connections()||ble_host_advertising())return false;
    // NimBLE requires no discovery procedure during GATT registration.
    // Preserve subscriptions and discard any reports from the old scan.
    scan_paused=true;
    if(!ble_host_scan_stop()){scan_paused=false;return false;}
    invalidate();smart_link=true;yield_link=yield;return true;
}
void ble_smart_link_registration_done(){
    RadioTransition lock;if(!lock||!smart_link)return;
    scan_paused=false;retry_count=0;
    if(count)start_scan();
}
bool ble_smart_link_release(){
    RadioTransition lock;if(!lock)return false;
    if(!smart_link)return true;
    scan_paused=true;invalidate();
    if(bluetooth_manager_powered()&&!stop_stack())return false;
    scan_paused=false;smart_link=false;yield_link=nullptr;++epoch;invalidate();
    restore_pending=users()>0;restore_at=millis();return true;
}
void ble_smart_link_restore_claims(){
    RadioTransition lock;if(!lock||!restore_pending)return;
    if(!users()||!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended){
        restore_pending=false;return;
    }
    if(int32_t(millis()-restore_at)<0)return;
    restore_at=millis()+5000;
    if(WiFi.getMode()!=WIFI_OFF||!stack_up(true))return;
    restore_pending=false;retry_count=0;
    if(count)start_scan();
}
bool ble_exclusive_acquire(BleOwner owner){
    RadioTransition lock;
    if(!lock||owner==BleOwner::None)return false;
    if(exclusive!=BleOwner::None||count||holds){
        radio_note_failure(RadioFailure::Busy,"BLE already owned");return false;
    }
    if(smart_link&&(!yield_link||!yield_link()))return false;
    if(!stack_up())return false;
    if(!ble_host_scan_stop() || ble_host_connections() || ble_host_advertising()){
        radio_note_failure(RadioFailure::Busy,"BLE host still in use");
        if(!manual)stop_stack();
        return false;
    }
    exclusive=owner;exclusive_closing=false;return true;
}
bool ble_scan_promote(ble_scan_cb_t scanner,BleOwner owner){
    RadioTransition lock;
    if(!lock||!scanner||owner!=BleOwner::GattExplorer||
       !radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended)return false;
    if(exclusive!=BleOwner::None||count!=1||consumers[0]!=scanner||holds){
        radio_note_failure(RadioFailure::Busy,"BLE other scan owner");return false;
    }
    if(smart_link&&(!yield_link||!yield_link()))return false;
    if(!ble_host_ready()||!ble_host_scan_stop())return false;
    exclusive=owner;exclusive_closing=false;count=0;consumers[0]=nullptr;
    invalidate();reports.close();retry_count=0;
    return true;
}
bool ble_exclusive_release(BleOwner owner){
    RadioTransition lock;if(!lock)return false;
    if(owner==BleOwner::None||exclusive!=owner)return exclusive==BleOwner::None;
    exclusive_closing=true;exclusive_retry_at=millis()+1000;
    const bool restore_manual=manual&&radio_mode_allows(RadioKind::Bluetooth)&&!radio_manager_stats().suspended;
    if(is_advertiser(owner)&&restore_manual&&ble_host_ready()){
        if(!ble_host_advertising_stop())return false;
        exclusive=BleOwner::None;exclusive_closing=false;return true;
    }
    // Connection owners may have in-flight callbacks or service definitions.
    // Stop the host cooperatively before releasing their ownership.
    if(bluetooth_manager_powered()&&!stop_stack())return false;
    exclusive=BleOwner::None;exclusive_closing=false;manual=false;++epoch;
    if(restore_manual)manual=stack_up();
    return true;
}
bool ble_advertiser_start(BleOwner owner,const uint8_t* data,uint8_t length,
                          uint16_t interval_ms,uint32_t duration_ms){
    RadioTransition lock;
    if(!lock||!is_advertiser(owner)||!data||!length||length>31||
       interval_ms<100||interval_ms>2000||!duration_ms||duration_ms>30000)return false;
    if(!ble_exclusive_acquire(owner))return false;
    if(ble_host_advertise(data,length,interval_ms,duration_ms))return true;
    ble_exclusive_release(owner);return false;
}
bool ble_advertiser_active(BleOwner owner){return is_advertiser(owner)&&exclusive==owner&&ble_host_advertising();}
bool ble_advertiser_active(){return is_advertiser(exclusive.load());}
bool bluetooth_manager_shutdown(){
    RadioTransition lock;if(!lock)return false;
    clear_claims();
    if(bluetooth_manager_powered()&&!stop_stack())return false;
    exclusive=BleOwner::None;exclusive_closing=false;smart_link=false;scan_paused=false;yield_link=nullptr;restore_pending=false;return true;
}
void bluetooth_manager_drain(){
    RadioTransition lock;if(!lock||radio_mode(RadioKind::Bluetooth)!=RadioMode::Off)return;
    bluetooth_manager_shutdown();
}
BleScanStats ble_scan_stats(){return {accepted.load(),dropped.load(),delivered.load(),scan_starts.load(),scan_failures.load(),expired.load()};}
void bluetooth_manager_tick(){
    ble_smart_link_restore_claims();
    // Cleanup cannot depend on the tool remaining visible or the radio
    // permission still being On/Auto. Keep a failed teardown owned.
    if(bluetooth_manager_exclusive_active()){
        RadioTransition lock;
        if(lock){
            const auto owner=exclusive.load();
            if(exclusive_closing&&int32_t(millis()-exclusive_retry_at)>=0)
                ble_exclusive_release(owner);
            else if(!exclusive_closing&&is_advertiser(owner)&&!ble_host_advertising())
                ble_exclusive_release(owner);
        }
    }
    if((!count&&!ble_host_scanning())||!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended)return;
    RadioTransition lock;if(!lock)return;
    if(!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended)return;
    const auto now=millis();
    if(count&&!scan_paused&&ble_host_ready()&&!ble_host_scanning()&&retry_count<3&&
       (retry_count==0||int32_t(now-retry_at)>=0)){
        ++retry_count;retry_at=now+1000;start_scan();
    }
    if(!count&&ble_host_scanning()&&int32_t(now-stop_retry_at)>=0){
        stop_retry_at=now+1000;ble_host_scan_stop();
    }
    PendingReport pending{};
    for(unsigned n=0;n<dispatch_budget&&reports.receive(pending);++n){
        if(scan_paused||pending.generation!=generation||!ble_host_ready())continue;
        // Do not assign stale observations to the watch's current GPS location
        // or produce delayed monitor alerts after a UI stall.
        if(uint32_t(millis()-pending.observed_ms)>1000){++expired;continue;}
        const auto& r=pending.report;
        if(r.length>sizeof(r.data))continue;
        const uint32_t current=generation;
        for(int i=0;i<count&&current==generation;++i){
            if(consumers[i])consumers[i](&r);
        }
        ++delivered;
    }
}
