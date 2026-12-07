#pragma once
#include <string>
#include <vector>
// Non-secret configuration snapshot. Never raw NVS, Vault or personal SD data.
constexpr size_t CONFIG_BACKUP_MAX=12288;
bool config_backup_name_valid(const char* name);
bool config_backup_list(std::vector<std::string>& names,unsigned page=0,bool* more=nullptr);
bool config_backup_create(std::string& name,std::string& message);
bool config_backup_inspect(const char* name,std::string& message);
bool config_backup_restore(const char* name,std::string& message);
// UI only: physical PIN confirmation; live Panel must not apply a restore.
bool config_backup_request_restore(const char* name,std::string* reason=nullptr);
void config_backup_screen_show();
bool config_backup_screen_back();
bool config_backup_screen_is_active();
