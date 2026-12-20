#pragma once
#include "vault_manager.h"
#include <string>

// Opt-in bounded datasets. Plain reads never load the Vault or invoke crypto.
// Each dataset has an independent persistent write policy; existing encrypted
// data stays encrypted even when no default key was configured.
namespace secure_storage {
enum class Dataset : uint8_t { Waypoints, NfcBefore, NfcAfter, NfcProfiles, CarHistory, GpsDatabase, Count };
const char* label(Dataset);
const char* path(Dataset);
// Display state without opening the Vault or file.
const char* policy_status(Dataset);
// Only configured key metadata (never key material), for the unlocked Vault UI.
struct ProtectionInfo {char key[vault::id_size]{};const char* status="Unavailable";const char* data_status="Not checked";bool available=false,sealed=false;};
bool protection_info(Dataset,ProtectionInfo&);
// Explicit administrative worker inspection; bounded GPS slots only. Reports
// observed formats, not successful authentication. No directory scan.
void inspect_protection_data(Dataset,ProtectionInfo&);
const ToolEntry* protection_tool(Dataset);
// Conservatively prevent deletion of configured Vault keys.
bool key_in_use(const char* id);
// Legacy query: returns true only when an encryption key is configured.
bool gps_database_key(char (&id)[33]);
uint32_t gps_database_revision();
// GPS owns the backup lifecycle and slot selection. This boundary owns the
// protection policy and file encoding; no key means plain, not disabled.
struct GpsDatabasePolicy {
    char key[33]{};
    uint32_t revision=0,epoch=0,grant=0;
    bool loaded=false;
    bool encrypted() const {return key[0]!=0;}
};
enum class GpsDatabaseRead:uint8_t {Missing,Invalid,Unavailable,Good,OtherPolicy};
constexpr size_t gps_database_limit=48*1024+64;
bool gps_database_policy(GpsDatabasePolicy&);
bool gps_database_current(const GpsDatabasePolicy&);
// Called on the existing SD worker with StorageAccess held. Only the two GPS
// slots and their staging file are accepted. Reads never downgrade a policy.
GpsDatabaseRead gps_database_read(const GpsDatabasePolicy&,const char* path,void* data,size_t capacity,size_t& used);
vault::Result gps_database_write(const GpsDatabasePolicy&,const char* path,const void* data,size_t size);
// Admin-only: assign a previously created Encryption Key (empty = disable
// before first protected write). Existing plaintext is not migrated.
vault::Result configure(Dataset,const char* key_id);
vault::Result read(Dataset,std::string& out);
vault::Result write(Dataset,const void* data,size_t size);
// Group files share the Waypoints authorization and encryption policy.
vault::Result read_waypoint_group(const char* path,std::string& out);
vault::Result write_waypoint_group(const char* path,const void* data,size_t size);
// Monthly history files have their own Car Finder grant and protection policy.
vault::Result read_car_history(const char* path,std::string& out);
vault::Result write_car_history(const char* path,const void* data,size_t size);
// NFC saved profiles retain their existing NVS backend. The reader supplies
// its actual identity (Saved Cards or Emulator); only Saved Cards may write.
vault::Result read_profiles(ToolId caller,std::string& out);
vault::Result write_profiles(const std::string& data);
// Native NFC library files use existing profile/capture policies and grants.
// Paths must be canonical descendants of the dataset-specific roots.
bool nfc_file_path(Dataset,const char* path);
vault::Result read_nfc_file(Dataset,const char* path,std::string& out);
vault::Result write_nfc_file(Dataset,const char* path,const void* data,size_t size,bool replace=false);
vault::Result remove_nfc_file(Dataset,const char* path);
bool nfc_comparison_policy_compatible();
// Panel-only preflight, on storage worker. User must also approve on watch.
// Protected libraries require an explicit Panel grant on the configured key.
bool nfc_panel_access();

}
