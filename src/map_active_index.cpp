#include "map_active_index.h"
namespace maps {
bool build_active_index(const Scope& s,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out){
    out.count=0;out.rules_applied=false;out.legacy_native=Metadata{};out.legacy_zoom_levels=0;out.buckets_ready=false;out.truncated=library.truncated;out.missing=false;out.metadata=Metadata{};
    if(!valid_scope(s)||library.count>library_limit)return false;
    for(unsigned i=0;i<library.count;++i){
        const auto& e=library.entries[i];if(!collection_covers(s,e.pack.path)||e.kind!=LayerKind::Archive||e.status!=LibraryStatus::Compatible)continue;
        if(out.count==scoped_limit){out.truncated=true;break;}
        auto& p=out.packs[out.count++];p=e.pack;p.primary=s.version==1&&in_folder(p.path,s.primary);
    }
    apply_spatial_rules(out,s,rules);return true;
}
}
