#pragma once
#include <cstddef>
#include <cstdint>
#include "shortcut_registry.h"
#ifndef TWATCH_SIMULATOR
#include <Arduino.h>
#include <esp_http_client.h>
#endif
namespace maps {
// Nonsecret reference only. Vault Api record contains the actual HTTP fields.
// Record detail must equal the exact HTTPS origin, user must be "maps".
struct MapAuth {char reference[129]{};};
bool valid_map_auth(const MapAuth&);
bool map_auth_origin(const char* url,char* out,size_t capacity);
bool map_auth_header_name(const char* name);
bool map_auth_header_value(const char* value);
bool map_auth_equal(const MapAuth&,const MapAuth&);
bool map_auth_active(const MapAuth&);
// Worker only. Exact origin and live Vault ACL, never return raw credentials.
#ifndef TWATCH_SIMULATOR
bool map_auth_apply(esp_http_client_handle_t client,const MapAuth& auth,const char* url,uint32_t& epoch);
bool map_auth_apply_for(esp_http_client_handle_t client,const MapAuth& auth,const char* url,uint32_t& epoch,ToolId caller,const char* user);
#endif
bool map_auth_current(const MapAuth& auth,uint32_t epoch);
}
