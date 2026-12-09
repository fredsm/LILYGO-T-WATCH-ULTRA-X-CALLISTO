#pragma once
#include <cstdint>
#include <cstddef>
namespace maps {
constexpr size_t map_name_capacity=80;
constexpr unsigned catalog_limit=32;
enum class PackState:uint8_t {Valid,Invalid,Unsupported};
struct Pack {
    char name[map_name_capacity]{};
    uint64_t bytes=0;
    double center_lat=0,center_lon=0;
    uint8_t min_zoom=0,max_zoom=0,tile_type=0;
    bool split=false,has_center=false;
    PackState state=PackState::Invalid;
};
struct Catalog {Pack packs[catalog_limit];unsigned count=0;bool truncated=false;};
// A name is a basename (including .pmtiles), never a path.
bool valid_map_name(const char* name);
// Caller owns output; scan on storage worker with a StorageAccess lease.
bool scan_catalog(Catalog& out);
// UI task only. NVS stores the chosen basename; empty means XYZ only.
// Missing persisted files remain selected until the user changes selection.
void selected_map(char* out,size_t capacity);
bool select_map(const char* name);
}
