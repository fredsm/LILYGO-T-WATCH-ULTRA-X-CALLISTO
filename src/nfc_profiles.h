#pragma once
#include <stdint.h>
#include "nfc_reader_manager.h"

// Only ordinary NDEF text/HTTP(S) content. No UIDs, keys, memory dumps,
// authentication records or arbitrary APDUs are stored or replayed.
constexpr unsigned NFC_PROFILE_LIMIT=8;
constexpr unsigned NFC_PROFILE_NAME_MAX=24;
constexpr unsigned NFC_PROFILE_PAYLOAD_MAX=220;
struct NfcProfile {
    char name[NFC_PROFILE_NAME_MAX+1]={};
    NfcPayloadKind kind=NfcPayloadKind::Text;
    char payload[NFC_PROFILE_PAYLOAD_MAX+1]={};
};
bool nfc_profile_valid(const NfcProfile& profile);
bool nfc_profiles_load();
bool nfc_profile_get(unsigned slot,NfcProfile& profile);
int nfc_profile_save(int slot,const NfcProfile& profile); // -1 = new; returns slot or -1
bool nfc_profile_remove(unsigned slot);
bool nfc_profile_from_read(const NfcReadResult& read,NfcProfile& profile);
