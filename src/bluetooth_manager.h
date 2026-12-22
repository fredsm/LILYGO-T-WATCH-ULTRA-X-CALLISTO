#pragma once
#include <stdint.h>
#include "ble_nimble_host.h"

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

typedef void (*ble_scan_cb_t)(const BleAdvertisement* report);
// Up to four shared passive scan consumers; idempotent add/remove.
// Reports are copied and delivered on the UI task, not the NimBLE host task.
bool ble_scan_add(ble_scan_cb_t cb);
void ble_scan_remove(ble_scan_cb_t cb);
bool ble_scan_active();    // Ownership.
bool ble_scan_confirmed(); // Actual scan state.
int ble_scan_consumer_count();
struct BleScanStats {uint32_t accepted,dropped,delivered,starts,start_failures,expired;};
BleScanStats ble_scan_stats();

// Dedicated background Smart Link lease. Scanners may join a live link.
using BleSmartLinkYield=bool(*)();
bool ble_smart_link_acquire(BleSmartLinkYield yield);
bool ble_smart_link_owned();
void ble_smart_link_registration_done(); // resume existing scan claims after quiet GATT registration
bool ble_smart_link_release(); // quiesce host, retain other claims
void ble_smart_link_restore_claims(); // after adapter buffers have been freed

// Non-scanning ownership (future GATT and CoC sessions).
bool ble_stack_acquire();
void ble_stack_release();
int ble_stack_user_count();
uint32_t ble_stack_epoch();

// Exclusive GAP/GATT procedures. A passive scan can be promoted only if it
// is the sole scanner; never evict other owners. Connection owners recycle
// their host on release so no stale GATT registrations or callbacks remain.
enum class BleOwner : uint8_t { None, TestAdvertisement, RemoteIdTest, GattExplorer, Mouse, SmartLinkSetup };
BleOwner ble_exclusive_owner();
bool ble_exclusive_acquire(BleOwner owner);
bool ble_scan_promote(ble_scan_cb_t sole_scanner,BleOwner owner);
bool ble_exclusive_release(BleOwner owner);
bool ble_advertiser_start(BleOwner owner,const uint8_t* data,uint8_t length,
                          uint16_t interval_ms,uint32_t duration_ms);
bool ble_advertiser_active(BleOwner owner);
bool ble_advertiser_active();
