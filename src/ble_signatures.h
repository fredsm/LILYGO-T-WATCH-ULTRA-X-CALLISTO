#pragma once
#include <stddef.h>
#include <stdint.h>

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
bool ble_signatures_monitoring();
bool ble_signatures_start();
void ble_signatures_stop();
void ble_signatures_observe(const uint8_t*,size_t,int,uint32_t);
unsigned ble_signatures_alert_count();
const BleSignatureAlert* ble_signatures_alert(unsigned); // newest first
uint32_t ble_signatures_alert_revision();
void ble_signatures_clear_alerts();
