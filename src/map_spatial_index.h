#pragma once
#include "map_scope.h"
#include "map_provider.h"
namespace maps {
struct SpatialPack {
    char path[scope_path_capacity]{};
    double west=0,south=0,east=0,north=0,area=0,center_lat=0,center_lon=0;
    uint8_t min_zoom=0,max_zoom=0,tile_type=0,priority=0;
    bool primary=false,bounded=false,has_center=false;
    SourceRole role=SourceRole::Base;uint8_t group=0,opacity=100,order=0;
};
struct SpatialIndex {SpatialPack packs[scoped_limit];unsigned count=0;bool truncated=false,missing=false;Metadata metadata{};
    uint32_t zoom_bits[max_zoom+1][(scoped_limit+31)/32]{};
    bool buckets_ready=false;
};
bool configure_pack(SpatialPack& pack,const LayerRule& rule,BasemapPreference pref);
void prepare_zoom_buckets(SpatialIndex& index);
unsigned zoom_candidate_count(const SpatialIndex& index,int zoom);
bool allowed_type(BasemapPreference preference,uint8_t tile_type);
bool intersects_tile(const SpatialPack& pack,TileKey key);
// Caller holds SD lease. Temporary discovery allocated in PSRAM.
bool build_spatial_index(const Scope& scope,SpatialIndex& out,const LayerRules* rules=nullptr,IndexContinue keep_going=nullptr);
// Output contains indices into index, best first. No I/O or dynamic allocation.
unsigned rank_candidates(const SpatialIndex& index,const Scope& scope,TileKey key,unsigned* output,unsigned capacity,SourceRole role=SourceRole::Base,uint8_t group=255);
}
