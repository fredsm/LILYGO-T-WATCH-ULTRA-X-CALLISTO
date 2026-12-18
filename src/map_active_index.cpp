#include "map_active_index.h"
namespace maps {
namespace {
bool selected(const Scope& s,const char* path){
    for(unsigned i=0;i<collection_count(s);++i)if(in_folder(path,collection_path(s,i)))return true;return false;
}
void metadata(SpatialIndex& out){
    out.metadata=Metadata{};bool primary=false;
    for(unsigned i=0;i<out.count;++i){auto& p=out.packs[i];
        for(int z=p.min_zoom;z<=p.max_zoom;++z)out.metadata.zoom_levels|=1u<<z;
        if(p.has_center&&(!out.metadata.has_region||(p.primary&&!primary))){out.metadata.has_region=true;out.metadata.region={p.center_lat,p.center_lon};primary=p.primary;}
    }
    for(int z=0;z<=max_zoom;++z)if(out.metadata.zoom_levels&(1u<<z)){out.metadata.min_zoom=z;break;}
    for(int z=max_zoom;z>=0;--z)if(out.metadata.zoom_levels&(1u<<z)){out.metadata.max_zoom=z;break;}
}
}
bool build_active_index(const Scope& s,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out){
    out.count=0;out.legacy_zoom_levels=0;out.buckets_ready=false;out.truncated=library.truncated;out.missing=false;out.metadata=Metadata{};
    if(!valid_scope(s)||library.count>library_limit)return false;
    for(unsigned i=0;i<library.count;++i){
        const auto& e=library.entries[i];if(!selected(s,e.pack.path)||e.kind!=LayerKind::Archive||e.status!=LibraryStatus::Compatible)continue;
        auto rule=rules?layer_rule(*rules,e.pack.path):LayerRule{};if(!rule.enabled)continue;
        if(out.count==scoped_limit){out.truncated=true;break;}
        auto& p=out.packs[out.count];p=e.pack;p.primary=s.version==1&&in_folder(p.path,s.primary);if(configure_pack(p,rule,s.basemap))++out.count;
    }
    metadata(out);prepare_zoom_buckets(out);return true;
}
}
