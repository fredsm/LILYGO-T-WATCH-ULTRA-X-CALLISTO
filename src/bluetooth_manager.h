#pragma once
#include <stdint.h>
#include "esp_gap_ble_api.h" // Temporary, data-only legacy scan adapter.

// Single NimBLE host, independent manual and tool claims. The controller
// remains powered until all owners release it. Auto never evicts a live owner.
bool bluetooth_manager_set_powered(bool on);
bool bluetooth_manager_manual_powered();
bool bluetooth_manager_release_manual();
bool bluetooth_manager_powered(); // Actual controller state, including partial teardown.
bool bluetooth_manager_ready();   // Confirmed NimBLE synchronization.
bool bluetooth_manager_address(uint8_t address[6]);
bool bluetooth_manager_unclaimed();
bool bluetooth_manager_release_unclaimed();
bool bluetooth_manager_exclusive_active();
void bluetooth_manager_drain();   // Off policy only.
bool bluetooth_manager_shutdown(); // Suspended shutdown lifecycle.
void bluetooth_manager_tick();    // UI task, bounded scan dispatch.

typedef void (*ble_scan_cb_t)(esp_ble_gap_cb_param_t *param);
// Up to four shared passive scan consumers; idempotent add/remove.
// Reports are copied and delivered on the UI task, not the NimBLE host task.
bool ble_scan_add(ble_scan_cb_t cb);
void ble_scan_remove(ble_scan_cb_t cb);
bool ble_scan_active();    // Ownership.
bool ble_scan_confirmed(); // Actual scan state.
int ble_scan_consumer_count();
struct BleScanStats {uint32_t accepted,dropped,delivered,starts,start_failures,expired;};
BleScanStats ble_scan_stats();

// Non-scanning ownership (future GATT and CoC sessions).
bool ble_stack_acquire();
void ble_stack_release();
int ble_stack_user_count();
uint32_t ble_stack_epoch();

// Migration fences. These legacy operations are intentionally unavailable
// until their NimBLE implementations replace the Bluedroid clients.
constexpr bool ble_legacy_gatt_available(){return false;}
constexpr bool ble_legacy_advertising_available(){return false;}
typedef void (*ble_gap_forward_t)(esp_gap_ble_cb_event_t event,
                                  esp_ble_gap_cb_param_t *param);
void ble_gap_forward_set(ble_gap_forward_t cb);
bool ble_exclusive_acquire();
bool ble_exclusive_release();
bool ble_advertiser_acquire();
void ble_advertiser_release();
bool ble_advertiser_active();
