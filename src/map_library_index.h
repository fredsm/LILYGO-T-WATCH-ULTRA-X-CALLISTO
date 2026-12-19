#pragma once
#include "map_spatial_index.h"
namespace maps {
constexpr unsigned library_limit=256;
enum class LibraryStatus:uint8_t {Unreadable,Unsupported,Compatible,Overlay};
struct LibraryEntry {
    SpatialPack pack;
    uint64_t bytes=0;
    uint32_t fingerprint=0;
    uint32_t identity=0;
    uint16_t parts=0;
    LayerKind kind=LayerKind::Archive;
    LibraryStatus status=LibraryStatus::Unreadable;
    uint8_t internal_compression=0,tile_compression=0;
    FileIssue issue=FileIssue::None;
};
struct LibraryIndex {
    LibraryEntry entries[library_limit];
    unsigned count=0;
    bool truncated=false;
    uint32_t fingerprint=0;
};
struct LibraryRefreshStats {
    unsigned reused=0,inspected=0,removed=0;
    uint32_t duration_ms=0;
    bool cache_read=false,cache_written=false;
};
constexpr char library_index_path[]="/maps/index/catalog.bin";
// Worker only, caller holds StorageAccess. Cache is disposable.
bool read_library_index(LibraryIndex& out);
bool write_library_index(const LibraryIndex& index);
bool refresh_library_index(LibraryIndex& out,bool force=false,LibraryRefreshStats* stats=nullptr,const Scope* selected_scope=nullptr,IndexContinue keep_going=nullptr);
// Candidate duplicate only: never suppress based on partial fingerprints.
bool possible_duplicate(const LibraryEntry& a,const LibraryEntry& b);
uint32_t library_fingerprint(const LibraryIndex& index);
}
