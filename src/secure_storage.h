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
// Conservatively prevent deletion of configured Vault keys.
bool key_in_use(const char* id);
// Receiver-private database never permits plaintext. Returns only configured key ID.
bool gps_database_key(char (&id)[33]);
uint32_t gps_database_revision();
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
