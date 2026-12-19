#pragma once
#include <stdint.h>
#include "nfc_reader_manager.h"
#include "shortcut_registry.h"

// Only ordinary NDEF text and explicitly supported URI schemes. No UIDs, keys, memory dumps,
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
void nfc_profiles_clear_cache();
bool nfc_profiles_load(ToolId caller=ToolId::NfcSaved);
bool nfc_profile_get(unsigned slot,NfcProfile& profile,ToolId caller=ToolId::NfcEmulator);
int nfc_profile_save(int slot,const NfcProfile& profile); // -1 = new; returns slot or -1
bool nfc_profile_remove(unsigned slot);
bool nfc_profile_from_read(const NfcReadResult& read,NfcProfile& profile);

// SD library: named groups and bounded pages, no always-resident catalog.
namespace nfc_library {
constexpr unsigned page_size=8;
struct Page {char names[page_size][NFC_PROFILE_NAME_MAX+1]{};unsigned count=0;bool more=false;};
bool valid_name(const char*);
bool list(const char* group,unsigned page,const char* filter,Page& out);
bool groups(unsigned page,Page& out);
bool load(const char* group,const char* name,NfcProfile&);
bool save(const char* group,const NfcProfile&,bool replace=false);
bool remove(const char* group,const char* name);
bool migrate_legacy(unsigned& copied);
// External input is ordinary plaintext; an existing exported file is read
// through the dataset's Vault policy, including authenticated decryption.
bool import_ndef(const char* name,NfcProfile&,bool from_exports=false);
bool export_ndef(const NfcProfile&);
bool import_native(const char* name,NfcProfile&,bool from_exports=false);
bool export_native(const NfcProfile&);
// Decode an externally supplied bounded plaintext file; never writes or
// decrypts a container. Shared by the local importer and Panel file input.
bool decode_import(const char* name,const void* data,size_t size,bool native,NfcProfile&);
}
