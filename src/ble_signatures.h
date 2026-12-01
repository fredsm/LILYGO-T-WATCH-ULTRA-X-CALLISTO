#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ble_builtin_signatures.h"

constexpr unsigned BLE_SIGNATURE_MAX=16;
constexpr unsigned BLE_ALERT_MAX=20;
enum class BleNameMatch:uint8_t { Exact, Prefix, Contains };
struct BleSignature {
    char label[25]{};
    char name[25]{};
    BleNameMatch name_match=BleNameMatch::Exact;
    int8_t min_rssi=-90;
    uint8_t ad_type=0; // 0 = no field constraint
    uint8_t pattern_len=0;
    uint8_t pattern[16]{}, mask[16]{};
    bool enabled=true;
};
struct BleSignatureAlert {
    char label[25]{};
    int8_t rssi=0;
    uint32_t seen_ms=0;
    char utc[21]{}; // UTC timestamp, empty if watch clock unavailable
    bool restored=false;
};
// Matches ONLY the advertisement passed in, not accumulated device state.
bool ble_signature_matches(const BleSignature&,const uint8_t*,size_t,int rssi);
bool ble_signature_valid(const BleSignature&);
bool ble_signature_parse_pattern(const char*,BleSignature&);
void ble_signature_format_pattern(const BleSignature&,char*,size_t);
void ble_signatures_load();
unsigned ble_signatures_count();
const BleSignature* ble_signatures_get(unsigned);
bool ble_signatures_put(unsigned,const BleSignature&); // index==count appends
bool ble_signatures_remove(unsigned);
bool ble_signatures_select_all(bool);
bool ble_signatures_replace(const BleSignature*,unsigned); // all-or-nothing
uint32_t ble_signatures_builtin_selection();
bool ble_signatures_select_builtins(uint32_t);
bool ble_signatures_monitoring();
bool ble_signatures_start();
void ble_signatures_stop();
void ble_signatures_observe(const uint8_t*,size_t,int,uint32_t);
unsigned ble_signatures_alert_count();
const BleSignatureAlert* ble_signatures_alert(unsigned); // newest first
uint32_t ble_signatures_alert_revision();
bool ble_signatures_clear_alerts();
bool ble_signatures_keep_history();
bool ble_signatures_set_keep_history(bool);
bool ble_signatures_vibrate();
bool ble_signatures_set_vibrate(bool);
void ble_signatures_service(uint32_t now); // bounded batched NVS flush on UI task
bool ble_signatures_history_save_failed();
#ifdef TWATCH_SIMULATOR
void ble_signatures_sim_reboot();
#endif
