#pragma once
#include "encryption_manager.h"

namespace encryption {
// Synchronous worker APIs, never called on the UI task. No replacement of
// existing destinations; callers should serialize access to their own paths.
// Plaintext is never staged when writing an encrypted file.
Result write_sd(const char* path,KeyView,uint64_t size,Read,void*);
Result read_sd(const char* path,KeyView,Write,void*);
Result encrypt_file(const char* source,const char* destination,KeyView);
Result decrypt_file(const char* source,const char* destination,KeyView);
// UI-safe asynchronous conversion using the exclusive storage worker.
// The input key is copied into a wipe-on-release job; poll before starting
// another conversion. Original files are never removed automatically.
bool start_sd_conversion(const char* source,const char* destination,KeyView,bool decrypt,uint32_t media_generation);
// Explicit plaintext export of a Vault-managed v2 file, with SD Manager grant.
bool start_sd_vault_decryption(const char* source,const char* destination,uint32_t media_generation);
bool sd_conversion_pending();
bool poll_sd_conversion(Result&);
}
