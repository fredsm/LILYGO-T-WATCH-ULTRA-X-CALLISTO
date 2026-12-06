#pragma once
#include <stddef.h>
#include <stdbool.h>
// Legacy compatibility before Vault setup. Once configured, generic callers
// cannot extract saved passwords, even when the Vault is unlocked.
bool wifi_creds_get(char* ssid,size_t ssid_sz,char* pass,size_t pass_sz);
// Internal WiFi Manager service only; never expose to other consumers.
bool wifi_creds_preferred_for_manager(char* ssid,size_t ssid_sz,char* pass,size_t pass_sz);
void wifi_creds_save(const char* ssid,const char* pass);
bool wifi_creds_pass_for(const char* ssid,char* pass,size_t pass_sz); // WiFi tool/service
bool wifi_creds_autoconnect();
bool wifi_creds_autoconnect_enabled();
bool wifi_creds_set_autoconnect(bool on,bool disconnect=true);
bool wifi_creds_legacy_available();
bool wifi_creds_migrate_to_vault(); // explicit unlocked migration, not boot
