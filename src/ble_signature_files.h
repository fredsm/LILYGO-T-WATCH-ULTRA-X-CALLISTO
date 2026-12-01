#pragma once
#include "ble_signatures.h"
#include <string>
constexpr size_t BLE_SIGNATURE_JSON_MAX=8192;
constexpr const char* BLE_SIGNATURE_FILE="/BLE/signatures.json";
// Pure codec, independent of the filesystem; destination unchanged on failure.
bool ble_signatures_decode_json(const char*,size_t,BleSignature*,unsigned&);
bool ble_signatures_encode_json(const BleSignature*,unsigned,std::string&);
enum class BleSignatureFileResult { Ok, Busy, Missing, Invalid, SaveFailed };
BleSignatureFileResult ble_signatures_import_sd(); // replaces rules after full validation
BleSignatureFileResult ble_signatures_export_sd();
