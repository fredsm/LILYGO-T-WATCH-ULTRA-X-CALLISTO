#pragma once
#include "wifi_beacon_manager.h"
#include "bluetooth_manager.h"
#include "radio_observation.h"
#include "radio_manager.h"
enum class ScanRadioClient : uint8_t { Scanner, Survey, Analyze, Test };

// Receive-only scheduler shared by Scanner, Wardriver, and Analyze.
//
// On this ESP32-S3 build WiFi-promiscuous and BLE-scan CANNOT run at the same
// time — doing so hard-crashes/reboots the watch (radio coexistence; it's the
// same root cause behind the INT_WDT reboots). So a scanner that wants to catch
// BOTH worlds must alternate them. This scheduler holds WiFi up for a slice,
// tears it fully down, holds BLE up for a slice, and repeats for a bounded session — never
// both ESP32 radios at once. The independently owned SX1262 can be
// used alongside either ESP32 slice, alternating LoRa/FSK if both selected.
//
// The caller supplies one WiFi-beacon callback and one BLE-scan callback; each
// fires only during its own slice. Detectors classify from those callbacks and
// don't touch the radio managers directly.

constexpr uint32_t SCAN_RADIO_SESSION_MS=60000;
// Legacy callback-only entry point for single-radio and scheduler tests.
// The selection overload also supports metadata-only consumers (null callbacks).
bool scan_radio_start(wifi_beacon_cb_t wifi_cb, ble_scan_cb_t ble_cb);
bool scan_radio_start(const RadioSelection&, wifi_beacon_cb_t, ble_scan_cb_t, ScanRadioClient,uint32_t duration_ms=SCAN_RADIO_SESSION_MS);
bool scan_radio_owned(ScanRadioClient);
RadioObservation scan_radio_observation();
const char* scan_radio_phase_name();
void scan_radio_stop();

// Pump from the main loop; switches the active slice when its time is up.
void scan_radio_tick();

// True while the WiFi slice is active, false during the BLE slice. For a status
// indicator ("scanning WiFi…" / "scanning BLE…").
bool scan_radio_wifi_phase();
bool scan_radio_running();
bool scan_radio_uses(RadioKind kind);

// True while waiting for the transition lock to release our callbacks.
bool scan_radio_stopping();
