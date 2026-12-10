#include "map_spatial_index.h"
#include "map_archive.h"
#include "map_active_index.h"
#include "pmtiles_reader.h"
#include "storage_manager.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <new>
namespace maps {
bool allowed_type(BasemapPreference pref,uint8_t type){
    if(type!=1&&type!=2)return false;
    if(pref==BasemapPreference::None)return false;
    if(pref==BasemapPreference::VectorOnly)return type==1;
    if(pref==BasemapPreference::RasterOnly)return type==2;
    return true;
}
bool intersects_tile(const SpatialPack& p,TileKey key){
    if(key.z<0||key.z>max_zoom||key.z<p.min_zoom||key.z>p.max_zoom)return false;
    const int n=1<<key.z;if(key.x<0||key.x>=n||key.y<0||key.y>=n)return false;
    if(!p.bounded)return true;
    const double west=360.0*key.x/n-180,east=360.0*(key.x+1)/n-180;
    const double north=map_geometry::unproject({0,double(key.y)*256},key.z).lat;
    const double south=map_geometry::unproject({0,double(key.y+1)*256},key.z).lat;
    if(south>p.north||north<p.south)return false;
    if(p.west<=p.east)return west<=p.east&&east>=p.west;
    return east>=p.west||west<=p.east;
}
bool build_spatial_index(const Scope& scope,SpatialIndex& out,const LayerRules* rules){
    out.count=0;out.metadata=Metadata{};out.truncated=false;out.missing=false;
    auto* memory=storage_allocate(sizeof(LibraryIndex));
    bool indexed=false;
    if(memory){
        auto* library=new(memory) LibraryIndex{};
        // Refresh currently validates all headers. Phase 7E adds incremental reuse.
        indexed=refresh_library_index(*library)&&!library->truncated&&load_active_index(scope,rules,*library,out);
        std::free(library);
    }
    // Preserve scoped discovery when the full library exceeds its budget,
    // or persistent index allocation fails.
    if(!indexed){
    auto* catalog=static_cast<ScopedCatalog*>(storage_allocate(sizeof(ScopedCatalog)));
    if(!catalog)return false;new(catalog) ScopedCatalog{};
    scan_scope(scope,*catalog);
    out.truncated=catalog->truncated;out.missing=catalog->missing;
    bool center_primary=false;
    for(unsigned i=0;i<catalog->count;++i){
        const auto& layer=catalog->layers[i];if(layer.kind!=LayerKind::Archive)continue;
        const auto rule=rules?layer_rule(*rules,layer.path):LayerRule{};if(!rule.enabled)continue;
        Archive a;if(!a.open_path(layer.path))continue;
        uint8_t bytes[pmtiles::header_bytes];pmtiles::Header h;
        if(!a.read(0,bytes,sizeof(bytes))||!pmtiles::parse_header(bytes,sizeof(bytes),a.size(),h))continue;
        if(!allowed_type(scope.basemap,h.tile_type)||h.min_zoom>max_zoom||
          (h.internal_compression!=1&&h.internal_compression!=2)||(h.tile_compression!=1&&h.tile_compression!=2))continue;
        auto& p=out.packs[out.count++];p=SpatialPack{};
        std::memcpy(p.path,layer.path,sizeof(p.path));p.primary=layer.primary;p.priority=rule.priority;
        p.min_zoom=h.min_zoom;p.max_zoom=std::min<int>(h.max_zoom,max_zoom);p.tile_type=h.tile_type;
        p.west=h.west;p.east=h.east;p.south=h.south;p.north=h.north;p.bounded=h.has_bounds;
        p.area=h.has_bounds?(h.north-h.south)*(h.east>=h.west?h.east-h.west:360+h.east-h.west):64801;
        p.center_lat=h.center_lat;p.center_lon=h.center_lon;
        p.has_center=h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180;
        for(int z=p.min_zoom;z<=p.max_zoom;++z)out.metadata.zoom_levels|=1u<<z;
        if(p.has_center&&(!out.metadata.has_region||(p.primary&&!center_primary))){
            out.metadata.has_region=true;out.metadata.region={p.center_lat,p.center_lon};center_primary=p.primary;
        }
    }
    catalog->~ScopedCatalog();std::free(catalog);
    }
    // Legacy XYZ is eligible only if the root was included and raster allowed.
    bool root=!std::strcmp(scope.primary,"/map");
    for(unsigned i=0;i<scope.count;++i)root|=!std::strcmp(scope.additional[i],"/map");
    if(root&&allowed_type(scope.basemap,2)){
        const auto legacy=legacy_png_provider().metadata();out.metadata.zoom_levels|=legacy.zoom_levels;
        if(!out.metadata.has_region&&legacy.has_region){out.metadata.has_region=true;out.metadata.region=legacy.region;}
    }
    for(int z=0;z<=max_zoom;++z)if(out.metadata.zoom_levels&(1u<<z)){out.metadata.min_zoom=z;break;}
    for(int z=max_zoom;z>=0;--z)if(out.metadata.zoom_levels&(1u<<z)){out.metadata.max_zoom=z;break;}
    return true;
}
unsigned rank_candidates(const SpatialIndex& index,const Scope& scope,TileKey key,unsigned* out,unsigned cap){
    if(!out||!cap)return 0;
    auto better=[&](unsigned i,unsigned j){
        const auto& a=index.packs[i];const auto& b=index.packs[j];
        const uint8_t preferred=scope.basemap==BasemapPreference::Raster||scope.basemap==BasemapPreference::RasterOnly?2:1;
        if((a.tile_type==preferred)!=(b.tile_type==preferred))return a.tile_type==preferred;
        if(scope.overlap==OverlapPreference::Coverage&&a.area!=b.area)return a.area<b.area;
        if(scope.overlap==OverlapPreference::Primary&&a.primary!=b.primary)return a.primary;
        if(a.priority!=b.priority)return a.priority>b.priority;
        if(a.primary!=b.primary)return a.primary;
        if(a.area!=b.area)return a.area<b.area;
        return std::strcmp(a.path,b.path)<0;
    };
    unsigned count=0;
    for(unsigned i=0;i<index.count;++i){
        if(!allowed_type(scope.basemap,index.packs[i].tile_type)||!intersects_tile(index.packs[i],key))continue;
        unsigned pos=0;while(pos<count&&!better(i,out[pos]))++pos;
        if(pos>=cap)continue;
        if(count<cap)++count;
        for(unsigned j=count-1;j>pos;--j)out[j]=out[j-1];out[pos]=i;
    }return count;
}
}
