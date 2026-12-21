#pragma once
#include "bluetooth_manager.h"
enum class BleInspectStatus : uint8_t { Idle, Connecting, Discovering, Complete, Failed, Cancelled };
struct BleInspectLine {char text[52]{};};
// Read-only service and characteristic discovery for an explicitly selected
// peripheral. No pairing, value reads, writes or subscriptions.
bool ble_inspect_begin(ble_scan_cb_t scanner,const uint8_t address[6],uint8_t address_type);
void ble_inspect_tick();
void ble_inspect_stop();
bool ble_inspect_next(BleInspectLine& line);
BleInspectStatus ble_inspect_status();
bool ble_inspect_truncated();
