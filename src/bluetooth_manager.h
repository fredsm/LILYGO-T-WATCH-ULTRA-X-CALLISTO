#pragma once
#include <stdint.h>
#include "esp_gap_ble_api.h"

// Core Bluetooth hardware manager: manual power, shared scan/stack users,
// and exclusive peripheral/advertiser leases.
//
// The ESP32 BT controller exposes a single GAP callback slot — the last call
// to esp_ble_gap_register_callback() wins. This module owns that single slot
// and dispatches each scan-result event to every registered consumer, so the
// wardriver and AirTag sniffer (and future features) can scan in parallel
// without trampling each other.
//
// The BT controller and Bluedroid stack are brought up on the first add and
// torn down on the last remove (reference-counted). Consumers are only called
// for actual inquiry-response scan results (ESP_GAP_SEARCH_INQ_RES_EVT) — the
// manager handles the SCAN_PARAM_SET_COMPLETE → start_scanning hand-off.

// Manual radio power is a single shared claim used by the Bluetooth screen,
// Quick Controls and the task manager. ON does not start scanning. OFF
// releases this claim; another legitimate tool owner may keep the radio up.
// Returns whether the requested power state was achieved.
bool bluetooth_manager_set_powered(bool on);
bool bluetooth_manager_manual_powered();
// Auto releases only the manual claim; success includes a live tool lease.
bool bluetooth_manager_release_manual();
bool bluetooth_manager_powered();
// Smart Power only. A live or manual lease is never a cleanup target.
bool bluetooth_manager_unclaimed();
bool bluetooth_manager_release_unclaimed();
bool bluetooth_manager_exclusive_active();
void bluetooth_manager_drain();

typedef void (*ble_scan_cb_t)(esp_ble_gap_cb_param_t *param);

// Register a consumer. Idempotent — calling twice with the same cb is a no-op.
// Returns false if the controller fails to come up on the first add or the
// consumer table is full (capacity 4 — raise BLE_SCAN_MAX_CONSUMERS if needed).
bool ble_scan_add(ble_scan_cb_t cb);

// --- non-scanning stack users (GATT server / advertiser) --------------------
// Hold the BT controller + Bluedroid stack up WITHOUT starting a scan. Shares
// the same lifecycle as the scan consumers: the stack comes up on the first
// hold-or-consumer and is torn down when the last of either leaves. Lets the
// phone link advertise on an otherwise idle radio, or ride along while the
// detectors scan.
bool ble_stack_acquire();
void ble_stack_release();

// Single forward slot for GAP events beyond scan results (advertising
// complete, scan-response set, adv start/stop). The manager owns the one GAP
// callback the stack offers; an advertiser registers here to see every event
// and picks out the ones it cares about. Set nullptr to detach.
typedef void (*ble_gap_forward_t)(esp_gap_ble_cb_event_t event,
                                  esp_ble_gap_cb_param_t *param);
void ble_gap_forward_set(ble_gap_forward_t cb);

// Unregister a consumer. The controller is torn down when all owners
// (including non-scanning and manual power claims) have released it.
void ble_scan_remove(ble_scan_cb_t cb);

// True if at least one consumer is registered.
bool ble_scan_active();

// How many consumers are currently registered. Useful for status UIs
// that want to surface "N scanners running" instead of just on/off.
int  ble_scan_consumer_count();
int ble_stack_user_count();
uint32_t ble_stack_epoch();

// Private GAP/GATTS peripheral lease. Refuses admission if any BLE/WiFi
// owner is active; release is retryable on incomplete driver shutdown.
bool ble_exclusive_acquire();
bool ble_exclusive_release();

// Exclusive advertising lease: no other scanner/advertiser or GATT owner.
bool ble_advertiser_acquire();
void ble_advertiser_release();
bool ble_advertiser_active();
