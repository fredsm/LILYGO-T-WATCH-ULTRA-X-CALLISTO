#pragma once
#include <Arduino.h>
#include <cstddef>

// Only allowlisted bulk preferences use this store. Small/boot-critical
// Preferences keep their existing NVS backend. Each operation owns FFat
// briefly; no lease is held across nested calls, Vault operations or UI waits.
class FlashPreferences {
    const char* ns_=nullptr;
    bool readonly_=true, healthy_=true;
public:
    bool begin(const char* ns,bool readonly=false);
    void end(){ns_=nullptr;}
    bool good() const{return healthy_;}
    bool isKey(const char* key);
    size_t getBytesLength(const char* key);
    size_t getBytes(const char* key,void* dest,size_t size);
    size_t putBytes(const char* key,const void* src,size_t size);
    String getString(const char* key,const char* fallback="");
    size_t putString(const char* key,const char* value);
    bool remove(const char* key);
    bool migrated_this_boot(const char* key) const;
};
// One bounded legacy-copy/reclamation step after stable startup, UI owner.
void flash_preferences_service();
#ifdef TWATCH_SIMULATOR
// Reboot only the migration bookkeeping, not the persisted files or NVS.
void flash_preferences_sim_reboot();
inline const char* sim_flash_preferences_fail_key=nullptr;
inline const char* sim_flash_preferences_fail_remove_key=nullptr;
#endif
