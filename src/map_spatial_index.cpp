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
bool configure_pack(SpatialPack& p,const LayerRule& rule,BasemapPreference pref){
    if(!rule.enabled)return false;
    p.role=effective_role(rule.role,p.tile_type);p.group=rule.group;p.opacity=rule.opacity;p.order=rule.order;p.priority=rule.priority;
    if(!p.opacity||pref==BasemapPreference::None)return false;
    if(p.role==SourceRole::Base&&!allowed_type(pref,p.tile_type))return false;
    if(p.role!=SourceRole::Base&&((pref==BasemapPreference::VectorOnly&&p.tile_type!=1)||(pref==BasemapPreference::RasterOnly&&p.tile_type!=2)))return false;
    p.min_zoom=std::max(p.min_zoom,rule.min_zoom);p.max_zoom=std::min(p.max_zoom,rule.max_zoom);return p.min_zoom<=p.max_zoom;
}
bool allowed_type(BasemapPreference pref,uint8_t type){
    if(type!=1&&type!=2)return false;
    if(pref==BasemapPreference::None)return false;
    if(pref==BasemapPreference::VectorOnly)return type==1;
    if(pref==BasemapPreference::RasterOnly)return type==2;
    return true;
}
namespace {
struct TileBounds {double west,east,south,north;};
bool tile_bounds(TileKey key,TileBounds& b){
    if(key.z<0||key.z>max_zoom)return false;
    const int n=1<<key.z;if(key.x<0||key.x>=n||key.y<0||key.y>=n)return false;
    b={360.0*key.x/n-180,360.0*(key.x+1)/n-180,map_geometry::unproject({0,double(key.y+1)*256},key.z).lat,map_geometry::unproject({0,double(key.y)*256},key.z).lat};
    return true;
}
bool intersects(const SpatialPack& p,int z,const TileBounds& b){
    if(z<p.min_zoom||z>p.max_zoom)return false;
    if(!p.bounded)return true;
    if(b.south>p.north||b.north<p.south)return false;
    if(p.west<=p.east)return b.west<=p.east&&b.east>=p.west;
    return b.east>=p.west||b.west<=p.east;
}
}
void apply_spatial_rules(SpatialIndex& index,const Scope& scope,const LayerRules* rules){
    index.metadata=Metadata{};bool primary=false;
    std::memset(index.eligible,0,sizeof(index.eligible));
    for(unsigned i=0;i<index.count&&i<scoped_limit;++i){
        auto& p=index.packs[i];
        if(!index.rules_applied){index.native_min[i]=p.min_zoom;index.native_max[i]=p.max_zoom;}
        p.min_zoom=index.native_min[i];p.max_zoom=index.native_max[i];
        if(!configure_pack(p,rules?layer_rule(*rules,p.path):LayerRule{},scope.basemap))continue;
        index.eligible[i/32]|=1u<<(i%32);
        for(int z=p.min_zoom;z<=p.max_zoom;++z)index.metadata.zoom_levels|=1u<<z;
        if(p.has_center&&(!index.metadata.has_region||(p.primary&&!primary))){
            index.metadata.has_region=true;index.metadata.region={p.center_lat,p.center_lon};primary=p.primary;
        }
    }
    index.rules_applied=true;
    index.legacy_zoom_levels=allowed_type(scope.basemap,2)?index.legacy_native.zoom_levels:0;
    index.metadata.zoom_levels|=index.legacy_zoom_levels;
    if(index.legacy_zoom_levels&&!index.metadata.has_region&&index.legacy_native.has_region){
        index.metadata.has_region=true;index.metadata.region=index.legacy_native.region;
    }
    for(int z=0;z<=max_zoom;++z)if(index.metadata.zoom_levels&(1u<<z)){index.metadata.min_zoom=z;break;}
    for(int z=max_zoom;z>=0;--z)if(index.metadata.zoom_levels&(1u<<z)){index.metadata.max_zoom=z;break;}
    prepare_zoom_buckets(index);
}
void prepare_zoom_buckets(SpatialIndex& index){
    std::memset(index.zoom_bits,0,sizeof(index.zoom_bits));
    for(unsigned i=0;i<index.count&&i<scoped_limit;++i){
        if(!pack_eligible(index,i))continue;
        const auto& p=index.packs[i];
        for(int z=p.min_zoom;z<=p.max_zoom&&z<=max_zoom;++z)index.zoom_bits[z][i/32]|=uint32_t(1)<<(i%32);
    }index.buckets_ready=true;
}
unsigned zoom_candidate_count(const SpatialIndex& index,int zoom){
    if(zoom<0||zoom>max_zoom)return 0;
    unsigned n=0;if(index.buckets_ready){for(auto word:index.zoom_bits[zoom])n+=__builtin_popcount(word);}
    else for(unsigned i=0;i<index.count&&i<scoped_limit;++i)n+=pack_eligible(index,i)&&zoom>=index.packs[i].min_zoom&&zoom<=index.packs[i].max_zoom;
    return n;
}
bool intersects_tile(const SpatialPack& p,TileKey key){
    TileBounds bounds{};return tile_bounds(key,bounds)&&intersects(p,key.z,bounds);
}
bool build_spatial_index(const Scope& scope,SpatialIndex& out,const LayerRules* rules,IndexContinue keep_going){
    out.count=0;out.rules_applied=false;out.legacy_native=Metadata{};out.legacy_zoom_levels=0;out.buckets_ready=false;out.metadata=Metadata{};out.truncated=false;out.missing=false;
    if(!collection_count(scope)){prepare_zoom_buckets(out);return true;}
    auto* memory=storage_allocate(sizeof(LibraryIndex));
    bool indexed=false;
    if(memory){
        auto* library=new(memory) LibraryIndex{};
        // Rescan names and bounded identities, reusing unchanged metadata.
        indexed=refresh_library_index(*library,false,nullptr,&scope,keep_going)&&!library->truncated&&build_active_index(scope,rules,*library,out);
        std::free(library);
    }
    // Preserve scoped discovery when the full library exceeds its budget,
    // or persistent index allocation fails.
    if(keep_going&&!keep_going())return false;
    if(!indexed){
    auto* catalog=static_cast<ScopedCatalog*>(storage_allocate(sizeof(ScopedCatalog)));
    if(!catalog)return false;new(catalog) ScopedCatalog{};
    scan_scope(scope,*catalog,true,keep_going);
    out.truncated=catalog->truncated;out.missing=catalog->missing;
    for(unsigned i=0;i<catalog->count;++i){
        if(keep_going&&!keep_going()){std::free(catalog);return false;}
        const auto& layer=catalog->layers[i];if(layer.kind!=LayerKind::Archive||layer.issue!=FileIssue::None)continue;
        Archive a;if(!a.open_path(layer.path))continue;
        uint8_t bytes[pmtiles::header_bytes];pmtiles::Header h;
        if(!a.read(0,bytes,sizeof(bytes))||!pmtiles::parse_header(bytes,sizeof(bytes),a.size(),h))continue;
        if((h.tile_type!=1&&h.tile_type!=2)||h.min_zoom>max_zoom||
          (h.internal_compression!=1&&h.internal_compression!=2)||(h.tile_compression!=1&&h.tile_compression!=2))continue;
        auto& p=out.packs[out.count];p=SpatialPack{};
        std::memcpy(p.path,layer.path,sizeof(p.path));p.primary=layer.primary;
        p.min_zoom=h.min_zoom;p.max_zoom=std::min<int>(h.max_zoom,max_zoom);p.tile_type=h.tile_type;
        p.west=h.west;p.east=h.east;p.south=h.south;p.north=h.north;p.bounded=h.has_bounds;
        p.area=h.has_bounds?(h.north-h.south)*(h.east>=h.west?h.east-h.west:360+h.east-h.west):64801;
        p.center_lat=h.center_lat;p.center_lon=h.center_lon;
        p.has_center=h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180;
        ++out.count;
    }
    catalog->~ScopedCatalog();std::free(catalog);
    }
    if(keep_going&&!keep_going())return false;
    // Legacy XYZ is eligible only if the root was included and raster allowed.
    bool root=!std::strcmp(scope.primary,"/map");
    for(unsigned i=0;i<scope.count;++i)root|=!std::strcmp(scope.additional[i],"/map");
    if(root)out.legacy_native=legacy_png_provider().metadata();
    apply_spatial_rules(out,scope,rules);return true;
}
unsigned rank_candidates(const SpatialIndex& index,const Scope& scope,TileKey key,unsigned* out,unsigned cap,SourceRole role,uint8_t group){
    TileBounds bounds{};if(!out||!cap||!tile_bounds(key,bounds))return 0;
    auto better=[&](unsigned i,unsigned j){
        const auto& a=index.packs[i];const auto& b=index.packs[j];
        const uint8_t preferred=scope.basemap==BasemapPreference::Raster||scope.basemap==BasemapPreference::RasterOnly||scope.basemap==BasemapPreference::Hybrid?2:1;
        if((a.tile_type==preferred)!=(b.tile_type==preferred))return a.tile_type==preferred;
        if(scope.overlap==OverlapPreference::Coverage&&a.area!=b.area)return a.area<b.area;
        if(scope.overlap==OverlapPreference::Primary&&a.primary!=b.primary)return a.primary;
        if(a.priority!=b.priority)return a.priority>b.priority;
        if(a.primary!=b.primary)return a.primary;
        if(a.area!=b.area)return a.area<b.area;
        return std::strcmp(a.path,b.path)<0;
    };
    unsigned count=0;
    auto consider=[&](unsigned i){
        if(i>=index.count||i>=scoped_limit||!pack_eligible(index,i)||index.packs[i].role!=role||(group!=255&&index.packs[i].group!=group)||!allowed_type(scope.basemap,index.packs[i].tile_type)||!intersects(index.packs[i],key.z,bounds))return;
        unsigned pos=0;while(pos<count&&!better(i,out[pos]))++pos;
        if(pos>=cap)return;
        if(count<cap)++count;
        for(unsigned j=count-1;j>pos;--j)out[j]=out[j-1];out[pos]=i;
    };
    if(index.buckets_ready){
        for(unsigned word=0;word<(scoped_limit+31)/32;++word){uint32_t bits=index.zoom_bits[key.z][word];while(bits){unsigned bit=__builtin_ctz(bits);bits&=bits-1;consider(word*32+bit);}}
    }else for(unsigned i=0;i<index.count&&i<scoped_limit;++i)consider(i);
    return count;
}
}
