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
    bool buckets_ready=false;uint32_t legacy_zoom_levels=0;
    Metadata legacy_native{};
    bool rules_applied=false;
    uint8_t native_min[scoped_limit]{},native_max[scoped_limit]{};
    uint32_t eligible[(scoped_limit+31)/32]{};

};
inline bool pack_eligible(const SpatialIndex& index,unsigned i){
    return i<index.count&&i<scoped_limit&&(!index.rules_applied||(index.eligible[i/32]&(1u<<(i%32))));
}
void apply_spatial_rules(SpatialIndex& index,const Scope& scope,const LayerRules* rules);
inline uint32_t location_zoom_mask(const SpatialIndex& index,map_geometry::Coordinate c){
    uint32_t mask=index.legacy_zoom_levels;
    for(unsigned i=0;i<index.count;++i){
        if(!pack_eligible(index,i))continue;
        const auto& p=index.packs[i];
        if(p.bounded&&(c.lat<p.south||c.lat>p.north||
            !(p.west<=p.east?(c.lon>=p.west&&c.lon<=p.east):(c.lon>=p.west||c.lon<=p.east))))continue;
        for(int z=p.min_zoom;z<=p.max_zoom&&z<=max_zoom;++z)mask|=1u<<z;
    }
    return mask;
}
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
