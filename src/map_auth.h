#pragma once
#include <cstddef>
#include <cstdint>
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
}
