#pragma once
#include <stdint.h>

enum : uint8_t {
    BLE_ADDRESS_PUBLIC=0, BLE_ADDRESS_RANDOM=1,
    BLE_EVENT_CONNECTABLE=0, BLE_EVENT_DIRECTED=1, BLE_EVENT_SCAN_RESPONSE=4
};
// Transport-neutral advertising report. The host owns its buffers;
// consumers must never retain a pointer to an HCI event.
struct BleAdvertisement {
    uint8_t address[6]{};
    uint8_t address_type=0, event_type=0, length=0;
    int8_t rssi=0;
    uint8_t data[31]{};
    bool connectable()const{return event_type==BLE_EVENT_CONNECTABLE||event_type==BLE_EVENT_DIRECTED;}
    bool scan_response()const{return event_type==BLE_EVENT_SCAN_RESPONSE;}
};
using BleReportSink=void(*)(const BleAdvertisement&);

// All lifecycle calls are serialized by the radio manager. The report sink
// runs on the host task and must not take RadioTransition or touch LVGL.
bool ble_host_start(BleReportSink sink);
bool ble_host_stop();
bool ble_host_ready();
// One optional coalesced work callback for the exclusive data transport.
// Register/post on UI; run on the native host. The host owns event lifetime
// and releases it after task exit, before port deinit/manual ON restoration.
using BleHostWork=void(*)();
bool ble_host_register_work(BleHostWork callback);
void ble_host_post_work();
bool ble_host_scan_start();
bool ble_host_scan_stop();
bool ble_host_scanning();
bool ble_host_address(uint8_t address[6]);
uint8_t ble_host_address_type();
unsigned ble_host_connections();
// Only the exclusive owner may advertise. Nonconnectable test reports have
// a host-enforced duration as well as the UI deadline.
bool ble_host_advertise(const uint8_t* data,uint8_t length,uint16_t interval_ms,uint32_t duration_ms);
bool ble_host_advertising();
bool ble_host_advertising_stop();
// Authenticated data-link interval transport (opt-in only, not a service).
struct BleIntervalRequest {uint16_t handle,minimum,maximum,latency,timeout;};
using BleIntervalSink=void(*)(uint16_t handle,bool ok,uint16_t interval,uint16_t latency);
void ble_host_interval_sink(BleIntervalSink sink);
bool ble_host_link_authenticated(uint16_t handle);
bool ble_host_interval_update(const BleIntervalRequest& request);

#ifdef TWATCH_SIMULATOR
// Fault injection and raw-report fixtures; no second Bluetooth host.
void ble_host_sim_report(const BleAdvertisement& report);
void ble_host_sim_sample();
void ble_host_sim_set_connections(unsigned count);
void ble_host_sim_set_authenticated(uint16_t handle);
void ble_host_sim_fail(bool start, bool scan, bool stop);
void ble_host_sim_advertising_failure(bool start,bool stop);
extern BleIntervalRequest sim_link_request;
extern int sim_link_error;
#endif
