#pragma once
#include "map_scope.h"
#include <cstdint>
namespace maps {
enum class PackAction:uint8_t {Inspect,Import,Rename,Delete};
struct PackDetails {
    uint64_t bytes=0;unsigned parts=0,sampled=0,passed=0;
    uint8_t tile_type=0,min_zoom=0,max_zoom=0;
    double west=0,south=0,east=0,north=0;
    bool bounds=false,compatible=false,root_valid=false,split=false;
};
struct PackOperation {PackAction action=PackAction::Inspect;char source[scope_path_capacity]{};char destination[scope_path_capacity]{};};
struct PackOutcome {PackDetails details;bool changed=false,success=false;char message[128]{};};
// Worker only. Mutation calls require exclusive maintenance ownership.
// Import moves an existing pack from /map/inbox into the chosen map folder.
// No overwrite; split manifest published last. Invalid split packs require
// manual SD Manager cleanup rather than guessing component identities.
bool manage_pack(const PackOperation& op,PackOutcome& out);
}
