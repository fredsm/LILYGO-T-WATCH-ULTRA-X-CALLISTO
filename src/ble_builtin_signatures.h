#pragma once
#include <stddef.h>
#include <stdint.h>
// Firmware-maintained groups; independent of custom-rule slots.
enum class BleBuiltin : uint8_t { FindMy, Meta, Serial, RemoteId, Hid, Count };
constexpr unsigned BLE_BUILTIN_COUNT=unsigned(BleBuiltin::Count);
constexpr uint32_t BLE_BUILTIN_ALL=(1u<<BLE_BUILTIN_COUNT)-1;
constexpr uint32_t ble_builtin_bit(BleBuiltin id){return 1u<<unsigned(id);}
const char* ble_builtin_label(BleBuiltin);
const char* ble_builtin_description(BleBuiltin);
uint32_t ble_builtin_matches(const uint8_t*,size_t);
// The Scanner/Wardriver logging adapters reuse these pure classifiers.
const uint8_t* ble_find_my_data(const uint8_t*,size_t,size_t& length);
bool ble_serial_match(const uint8_t*,size_t,char* name=nullptr,size_t name_size=0);
const uint8_t* ble_remote_id_data(const uint8_t*,size_t,size_t& length);
