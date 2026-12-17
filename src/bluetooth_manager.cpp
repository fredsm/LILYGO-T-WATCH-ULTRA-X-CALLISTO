#include "memory_manager.h"
#include "boot_recovery.h"
#include "radio_manager.h"
#include "bluetooth_manager.h"
#include "ble_link_power.h"
#include "wifi_beacon_manager.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_wifi.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <atomic>

#define BLE_SCAN_MAX_CONSUMERS 4

static ble_scan_cb_t     s_consumers[BLE_SCAN_MAX_CONSUMERS] = {};
static std::atomic<int>  s_consumer_count{0};
static std::atomic<bool> s_exclusive{false}; // private GAP/GATTS owner
static std::atomic<bool> s_manual_power{false};
static std::atomic<int>  s_stack_holds{0};   // ble_stack_acquire() refs
static ble_gap_forward_t s_gap_forward    = nullptr;

static void gap_cb(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    if(event==ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT){
        const auto& update=param->update_conn_params;
        ble_link_result(update.bda,update.status==ESP_BT_STATUS_SUCCESS,update.conn_int,update.latency);
    }
    // Advertiser (phone link) sees everything first — it filters for the
    // adv-lifecycle events and ignores the scan traffic below.
    if (s_gap_forward) s_gap_forward(event, param);

    // Re-arm the scan after the controller acknowledges our params. If every
    // consumer left during the brief async window, do nothing.
    if (event == ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT) {
        Serial.printf("[BLE] PARAM_SET_COMPLETE status=%d consumers=%d\n",
                      param->scan_param_cmpl.status, s_consumer_count.load());
        if (s_consumer_count > 0 && radio_mode_allows(RadioKind::Bluetooth)) {
            esp_err_t r = esp_ble_gap_start_scanning(0);
            Serial.printf("[BLE] start_scanning ret=%d\n", (int)r);
        }
        return;
    }
    if (event == ESP_GAP_BLE_SCAN_START_COMPLETE_EVT) {
        Serial.printf("[BLE] SCAN_START_COMPLETE status=%d\n",
                      param->scan_start_cmpl.status);
        return;
    }
    if (event != ESP_GAP_BLE_SCAN_RESULT_EVT || !radio_mode_allows(RadioKind::Bluetooth)) return;
    if (param->scan_rst.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) return;

    static int s_rc = 0;
    if (s_rc < 6) Serial.printf("[BLE] scan_result #%d\n", ++s_rc);

    // Fan out to every registered consumer. Each one applies its own filter.
    for (int i = 0; i < s_consumer_count; i++) {
        if (s_consumers[i]) s_consumers[i](param);
    }
}

// State-aware bring-up of the controller + Bluedroid, WITHOUT touching scan
// state — mirrors the pattern wardriver_screen.cpp had before this refactor so
// we can re-attach gracefully if the controller was already initialised by
// something outside our control. Scan arming lives in arm_scanning() so a
// GATT-only user doesn't burn power sweeping channels it never reads.
static bool stack_up()
{
    RadioTransition transition;
    if(!transition)return false;
    if(!radio_mode_allows(RadioKind::Bluetooth)){radio_note_failure(RadioFailure::Disabled,"BLE startup");return false;}
    if(radio_job_busy()||radio_session_active()==RadioSession::ESPNow){radio_note_failure(RadioFailure::Busy,"BLE startup");return false;}
    if(radio_manager_stats().suspended){radio_note_failure(RadioFailure::Suspended,"BLE startup");return false;}
    const bool controller_was_idle=esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE;
    if(WiFi.getMode()!=WIFI_OFF && (radio_mode(RadioKind::Wifi)==RadioMode::On||WiFi.status()==WL_CONNECTED||wifi_beacon_active())){
        radio_note_failure(RadioFailure::OtherRadio,"WiFi owned");return false;
    }
    // Keep the Wi-Fi/BLE exclusion. Prefer Arduino shutdown, which also
    // resets its cached initialization state; never deinit an idle driver.
    if (WiFi.getMode()!=WIFI_OFF && !WiFi.mode(WIFI_OFF)) {
        if(radio_manager_stats().last_failure==RadioFailure::None)
            radio_note_failure(RadioFailure::Driver,"WiFi.mode(OFF)");
        return false;
    }
    wifi_mode_t wifi_mode;
    if(esp_wifi_get_mode(&wifi_mode)==ESP_OK){
        // An externally initialized/partially started IDF driver remains.
        // Do not initialize BLE until it is fully released.
        esp_wifi_stop();
        if(esp_wifi_deinit()!=ESP_OK)return false;
        delay(80);
    }

    // BLE-only firmware: on the classic ESP32 the controller reserves RAM for
    // BR/EDR we never use, so hand it back before init. The S3 has no Classic BT
    // so this frees little here, but it's the correct, harmless call (returns an
    // error we ignore if there's nothing to release or the controller isn't
    // IDLE) and keeps the choke point right if this ever runs on an ESP32.
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
        esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    }

    Serial.printf("[BLE] stack_up: freeHeap=%u maxBlock=%u\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());

    // Safety net: if the largest contiguous block is still too small for the BT
    // host to come up, bail out cleanly instead of freezing the whole watch. A
    // failed audit that leaves the UI alive beats a lock-up that needs RESET.
    const auto largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if (esp_bluedroid_get_status()!=ESP_BLUEDROID_STATUS_ENABLED && !tw_memory::radio_ready()) {
        Serial.printf("[BLE] stack_up ABORT: maxBlock %u < 40K, would hang\n",
                      (unsigned)largest);
        radio_note_failure(RadioFailure::LowMemory,"BLE 40 KB heap guard");
        return false;
    }

    bool ok = true;
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
        esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
        boot_risk_set(BootRisk::BleControllerInit);
        ok = (esp_bt_controller_init(&bt_cfg) == ESP_OK);
        boot_risk_set(BootRisk::None);
        Serial.printf("[BLE] controller_init ok=%d\n", ok);
    }
    if (ok && esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) {
        boot_risk_set(BootRisk::BleControllerEnable);
        ok = (esp_bt_controller_enable(ESP_BT_MODE_BLE) == ESP_OK);
        boot_risk_set(BootRisk::None);
        Serial.printf("[BLE] controller_enable ok=%d\n", ok);
    }
    if (ok && esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED) {
        boot_risk_set(BootRisk::BleHostInit);
        ok = (esp_bluedroid_init() == ESP_OK);
        boot_risk_set(BootRisk::None);
        Serial.printf("[BLE] bluedroid_init ok=%d\n", ok);
    }
    if (ok && esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED) {
        boot_risk_set(BootRisk::BleHostEnable);
        ok = (esp_bluedroid_enable() == ESP_OK);
        boot_risk_set(BootRisk::None);
        Serial.printf("[BLE] bluedroid_enable ok=%d\n", ok);
    }
    if (!ok) {
        // Roll back partially initialized resources only if we started them.
        if(controller_was_idle){
            if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_ENABLED)esp_bluedroid_disable();
            if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_INITIALIZED)esp_bluedroid_deinit();
            if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED)esp_bt_controller_disable();
            if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_INITED)esp_bt_controller_deinit();
        }
        Serial.println("[BLE] stack_up FAILED"); return false;
    }

    if (esp_ble_gap_register_callback(gap_cb) != ESP_OK) {
        radio_note_failure(RadioFailure::Driver,"BLE GAP callback");
        if(controller_was_idle){
            esp_bluedroid_disable(); esp_bluedroid_deinit();
            esp_bt_controller_disable(); esp_bt_controller_deinit();
        }
        return false;
    }
    Serial.println("[BLE] stack_up OK");
    return true;
}

static void arm_scanning()
{
    esp_ble_scan_params_t scan_params = {
        BLE_SCAN_TYPE_PASSIVE,
        BLE_ADDR_TYPE_PUBLIC,
        BLE_SCAN_FILTER_ALLOW_ALL,
        0x50,
        0x30,
        BLE_SCAN_DUPLICATE_DISABLE
    };
    // esp_ble_gap_set_scan_params will trigger SCAN_PARAM_SET_COMPLETE_EVT,
    // which gap_cb above turns into a start_scanning call.
    Serial.println("[BLE] arm_scanning: set_scan_params...");
    esp_err_t r = esp_ble_gap_set_scan_params(&scan_params);
    Serial.printf("[BLE] arm_scanning: set_scan_params ret=%d\n", (int)r);
}

static void tear_down_controller()
{
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_ENABLED){
        esp_ble_gap_stop_scanning();
        if(esp_bluedroid_disable()!=ESP_OK)return;
    }
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_INITIALIZED && esp_bluedroid_deinit()!=ESP_OK)return;
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED && esp_bt_controller_disable()!=ESP_OK)return;
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_INITED)esp_bt_controller_deinit();
}

// The stack stays up while anyone — scanner or GATT holder — still wants it.
static int total_users() { return s_consumer_count + s_stack_holds + (s_manual_power?1:0); }

bool bluetooth_manager_exclusive_active(){return s_exclusive;}
bool bluetooth_manager_manual_powered(){return s_manual_power;}
bool bluetooth_manager_powered(){return esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE;}
bool bluetooth_manager_set_powered(bool on){
    RadioTransition transition;
    if(!transition)return false;
    if(on){
        if(!radio_mode_allows(RadioKind::Bluetooth)){radio_note_failure(RadioFailure::Disabled,"BLE manual power");return false;}
        if(s_manual_power)return true;
        if(s_exclusive){radio_note_failure(RadioFailure::Busy,"BLE exclusively owned");return false;}
        if(total_users()==0&&!stack_up())return false;
        s_manual_power=true;
        return true;
    }
    s_manual_power=false;
    // Never tear down another tool's stack or private GAP/GATT callbacks.
    if(!s_exclusive&&total_users()==0&&bluetooth_manager_powered())tear_down_controller();
    return !bluetooth_manager_powered();
}

bool bluetooth_manager_unclaimed(){
    return !s_exclusive && total_users()==0 && !s_gap_forward && bluetooth_manager_powered();
}
bool bluetooth_manager_release_unclaimed(){
    RadioTransition lock;
    if(!lock || radio_mode(RadioKind::Bluetooth)!=RadioMode::Auto ||
       radio_job_busy() || radio_session_active()!=RadioSession::None ||
       radio_manager_stats().suspended || WiFi.getMode()!=WIFI_OFF ||
       !bluetooth_manager_unclaimed())return false;
    tear_down_controller();
    return !bluetooth_manager_powered();
}

bool bluetooth_manager_release_manual(){
    RadioTransition lock;if(!lock)return false;
    bluetooth_manager_set_powered(false);
    return !s_manual_power&&(s_exclusive||total_users()>0||!bluetooth_manager_powered());
}

bool ble_scan_add(ble_scan_cb_t cb)
{
    RadioTransition transition;
    if (!transition || !cb || !radio_mode_allows(RadioKind::Bluetooth)) return false;
    if(s_exclusive){radio_note_failure(RadioFailure::Busy,"BLE mouse owns radio");return false;}

    // Idempotent: already-registered cbs aren't added twice.
    for (int i = 0; i < s_consumer_count; i++)
        if (s_consumers[i] == cb) return true;

    if (s_consumer_count >= BLE_SCAN_MAX_CONSUMERS) return false;

    bool stack_was_down = (total_users() == 0);
    bool first_scanner  = (s_consumer_count == 0);
    s_consumers[s_consumer_count++] = cb;

    if (stack_was_down && !stack_up()) {
        s_consumer_count--;
        return false;
    }
    // Arm the scan whenever scanning transitions 0 -> 1, even if a GATT
    // holder already had the stack up without scanning.
    if (first_scanner) arm_scanning();
    return true;
}

void ble_scan_remove(ble_scan_cb_t cb)
{
    RadioTransition transition;
    if(!transition)return;
    for (int i = 0; i < s_consumer_count; i++) {
        if (s_consumers[i] == cb) {
            for (int j = i; j < s_consumer_count - 1; j++)
                s_consumers[j] = s_consumers[j + 1];
            s_consumers[--s_consumer_count] = nullptr;
            if (s_consumer_count == 0) {
                if (total_users() == 0&&radio_mode_allows(RadioKind::Bluetooth))
                    tear_down_controller();
                else
                    // A GATT holder still needs the stack — just go quiet.
                    esp_ble_gap_stop_scanning();
            }
            return;
        }
    }
}

static std::atomic<uint32_t> stack_epoch{0};
uint32_t ble_stack_epoch(){return stack_epoch.load();}
int ble_stack_user_count(){return s_stack_holds.load();}

bool ble_stack_acquire()
{
    RadioTransition transition;
    if(!transition||!radio_mode_allows(RadioKind::Bluetooth))return false;
    if(s_exclusive){radio_note_failure(RadioFailure::Busy,"BLE mouse owns radio");return false;}
    if (total_users() == 0 && !stack_up())
        return false;
    s_stack_holds++;
    return true;
}

void ble_stack_release()
{
    RadioTransition transition;
    if(!transition)return;
    if (s_stack_holds <= 0) return;
    if(--s_stack_holds==0)++stack_epoch;
    if (total_users() == 0&&radio_mode_allows(RadioKind::Bluetooth))
        tear_down_controller();
}

void ble_gap_forward_set(ble_gap_forward_t cb)
{
    s_gap_forward = cb;
}

bool ble_scan_active()
{
    return s_consumer_count > 0;
}

int ble_scan_consumer_count()
{
    return s_consumer_count;
}

// An exclusive peripheral installs its own GAP/GATTS callbacks. Never attach
// to an existing controller (even if no scan is running).
bool ble_exclusive_acquire()
{
    RadioTransition transition;
    if(!transition)return false;
    if(!radio_mode_allows(RadioKind::Bluetooth))return false;
    // Transfer an idle On claim to the exclusive consumer. Do not evict scanners.
    if(!s_exclusive&&s_manual_power&&total_users()==1&&radio_mode(RadioKind::Bluetooth)==RadioMode::On)
        bluetooth_manager_set_powered(false);
    if(s_exclusive || total_users()!=0 ||
       esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE ||
       esp_bluedroid_get_status()!=ESP_BLUEDROID_STATUS_UNINITIALIZED){
        radio_note_failure(RadioFailure::Busy,"BLE already owned");return false;
    }
    wifi_mode_t mode;
    if(!radio_action_allowed(RadioAction::BleUp,esp_wifi_get_mode(&mode)==ESP_OK,false))
        return false;
    if(!stack_up())return false;
    s_exclusive=true;
    return true;
}
bool ble_exclusive_release()
{
    RadioTransition transition;
    if(!transition)return false;
    if(!s_exclusive)return true;
    tear_down_controller();
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE ||
       esp_bluedroid_get_status()!=ESP_BLUEDROID_STATUS_UNINITIALIZED){
        radio_note_failure(RadioFailure::Driver,"BLE teardown incomplete");
        return false;
    }
    s_exclusive=false;
    return true;
}

namespace { bool advertiser_owned=false; }
bool ble_advertiser_acquire(){
    if(advertiser_owned||!ble_exclusive_acquire())return false;
    advertiser_owned=true;return true;
}
void ble_advertiser_release(){
    if(!advertiser_owned)return;
    esp_ble_gap_stop_advertising();ble_gap_forward_set(nullptr);
    if(ble_exclusive_release())advertiser_owned=false;
}
bool ble_advertiser_active(){return advertiser_owned;}

void bluetooth_manager_drain(){
    RadioTransition lock;if(!lock)return;
    if(radio_mode(RadioKind::Bluetooth)!=RadioMode::Off)return;
    // Exclusive owners have their own asynchronous shutdown handshake.
    if(s_exclusive)return;
    s_manual_power=false;
    ++stack_epoch;
    s_consumer_count=0;s_stack_holds=0;s_gap_forward=nullptr;
    for(auto& cb:s_consumers)cb=nullptr;
    if(bluetooth_manager_powered())tear_down_controller();
}
