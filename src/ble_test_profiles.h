#pragma once
#include <stddef.h>
#include <stdint.h>

// Explicit lab-only advertisements, with a mandatory TW-TEST prefix.
// All profiles are non-connectable and bounded; no raw or impersonation data.
constexpr unsigned BLE_TEST_PROFILE_COUNT=4;
struct BleTestProfile{
    char suffix[13]{};
    uint8_t duration_s=30;
    uint16_t interval_ms=500;
};
bool ble_test_profile_valid(const BleTestProfile&);
bool ble_test_profile_get(unsigned,BleTestProfile&);
bool ble_test_profile_put(unsigned,const BleTestProfile&);
size_t ble_test_profile_payload(const BleTestProfile&,uint8_t*,size_t);
void ble_test_profile_name(const BleTestProfile&,char*,size_t);
