#pragma once
#include <stdint.h>

// Transport-neutral legacy advertising report. The host owns its buffers;
// consumers must never retain a pointer to an HCI event.
struct BleAdvertisement {
    uint8_t address[6]{};
    uint8_t address_type=0, event_type=0, length=0;
    int8_t rssi=0;
    uint8_t data[31]{};
};
using BleReportSink=void(*)(const BleAdvertisement&);

// All lifecycle calls are serialized by the radio manager. The report sink
// runs on the host task and must not take RadioTransition or touch LVGL.
bool ble_host_start(BleReportSink sink);
bool ble_host_stop();
bool ble_host_ready();
bool ble_host_scan_start();
bool ble_host_scan_stop();
bool ble_host_scanning();
bool ble_host_address(uint8_t address[6]);

#ifdef TWATCH_SIMULATOR
// Fault injection and raw-report fixtures; no second Bluetooth host.
void ble_host_sim_report(const BleAdvertisement& report);
void ble_host_sim_sample();
void ble_host_sim_fail(bool start, bool scan, bool stop);
#endif
