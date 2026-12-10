#include "map_active_index.h"
#include <SD.h>
#include <cstring>
#include <cmath>
#include <algorithm>
namespace maps {
namespace {
constexpr uint32_t magic=0x4d414932,version=2;
struct Header{uint32_t magic,version,record_size,fingerprint,count,flags,checksum;};
uint32_t hash(uint32_t h,const void* data,size_t n){auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
bool selected(const Scope& s,const char* path){
    for(unsigned i=0;i<collection_count(s);++i)if(in_folder(path,collection_path(s,i)))return true;return false;
}
bool valid(const SpatialPack& p){
    return std::memchr(p.path,0,sizeof(p.path))&&valid_archive_path(p.path)&&map_data_path(p.path)&&p.min_zoom<=p.max_zoom&&p.max_zoom<=max_zoom&&(p.tile_type==1||p.tile_type==2)&&p.priority<=100&&unsigned(p.role)<=unsigned(SourceRole::RasterOverlay)&&p.group<=4&&p.opacity<=100&&std::isfinite(p.area)&&std::isfinite(p.west)&&std::isfinite(p.east)&&std::isfinite(p.south)&&std::isfinite(p.north)&&std::isfinite(p.center_lat)&&std::isfinite(p.center_lon);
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
uint32_t active_fingerprint(const Scope& s,const LayerRules* rules,const LibraryIndex& library){
    uint32_t h=2166136261u;h=hash(h,&s.version,sizeof(s.version));h=hash(h,&s.basemap,sizeof(s.basemap));h=hash(h,&s.overlap,sizeof(s.overlap));
    unsigned n=collection_count(s);h=hash(h,&n,sizeof(n));
    for(unsigned i=0;i<n;++i){auto* path=collection_path(s,i);h=hash(h,path,std::strlen(path)+1);}
    h=hash(h,&library.truncated,sizeof(library.truncated));
    for(unsigned i=0;i<library.count;++i){
        const auto& e=library.entries[i];if(!selected(s,e.pack.path))continue;
        h=hash(h,e.pack.path,std::strlen(e.pack.path)+1);h=hash(h,&e.fingerprint,sizeof(e.fingerprint));h=hash(h,&e.status,sizeof(e.status));h=hash(h,&e.kind,sizeof(e.kind));
        h=hash(h,&e.identity,sizeof(e.identity));h=hash(h,&e.bytes,sizeof(e.bytes));h=hash(h,&e.parts,sizeof(e.parts));
        if(rules){auto rule=layer_rule(*rules,e.pack.path);h=hash(h,&rule.enabled,sizeof(rule.enabled));h=hash(h,&rule.priority,sizeof(rule.priority));h=hash(h,&rule.role,sizeof(rule.role));h=hash(h,&rule.group,sizeof(rule.group));h=hash(h,&rule.opacity,sizeof(rule.opacity));h=hash(h,&rule.order,sizeof(rule.order));h=hash(h,&rule.min_zoom,sizeof(rule.min_zoom));h=hash(h,&rule.max_zoom,sizeof(rule.max_zoom));}
    }
    return h;
}
bool build_active_index(const Scope& s,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out){
    out.count=0;out.buckets_ready=false;out.truncated=library.truncated;out.missing=false;out.metadata=Metadata{};
    if(!valid_scope(s)||library.count>library_limit)return false;
    for(unsigned i=0;i<library.count;++i){
        const auto& e=library.entries[i];if(!selected(s,e.pack.path)||e.kind!=LayerKind::Archive||e.status!=LibraryStatus::Compatible)continue;
        auto rule=rules?layer_rule(*rules,e.pack.path):LayerRule{};if(!rule.enabled)continue;
        if(out.count==scoped_limit){out.truncated=true;break;}
        auto& p=out.packs[out.count];p=e.pack;p.primary=s.version==1&&in_folder(p.path,s.primary);if(configure_pack(p,rule,s.basemap))++out.count;
    }
    metadata(out);prepare_zoom_buckets(out);return true;
}
bool read_active_index(uint32_t fingerprint,SpatialIndex& out){
    out.count=0;out.buckets_ready=false;out.truncated=false;out.missing=false;out.metadata=Metadata{};
    auto f=SD.open(active_index_path,FILE_READ);if(!f)return false;Header h{};
    bool ok=f.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&h.magic==magic&&h.version==version&&h.record_size==sizeof(SpatialPack)&&h.fingerprint==fingerprint&&h.count<=scoped_limit&&h.flags<=1&&f.size()==sizeof(h)+size_t(h.count)*sizeof(SpatialPack);
    uint32_t sum=2166136261u;
    for(unsigned i=0;ok&&i<h.count;++i){auto& p=out.packs[i];ok=f.read(reinterpret_cast<uint8_t*>(&p),sizeof(p))==sizeof(p)&&valid(p);if(ok)sum=hash(sum,&p,sizeof(p));}
    f.close();if(!ok||sum!=h.checksum)return false;out.count=h.count;out.truncated=h.flags;metadata(out);prepare_zoom_buckets(out);return true;
}
bool write_active_index(uint32_t fingerprint,const SpatialIndex& index){
    if(index.count>scoped_limit)return false;
    if(!SD.exists("/maps")&&!SD.mkdir("/maps"))return false;
    if(!SD.exists(map_index_root)&&!SD.mkdir(map_index_root))return false;
    Header h{magic,version,sizeof(SpatialPack),fingerprint,index.count,index.truncated?1u:0u,2166136261u};
    for(unsigned i=0;i<index.count;++i){if(!valid(index.packs[i]))return false;h.checksum=hash(h.checksum,&index.packs[i],sizeof(SpatialPack));}
    constexpr char tmp[]="/maps/index/active.tmp";if(SD.exists(tmp)&&!SD.remove(tmp))return false;
    auto f=SD.open(tmp,FILE_WRITE);if(!f)return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h);
    for(unsigned i=0;ok&&i<index.count;++i)ok=f.write(reinterpret_cast<const uint8_t*>(&index.packs[i]),sizeof(SpatialPack))==sizeof(SpatialPack);
    f.flush();ok=ok&&f.size()==sizeof(h)+size_t(index.count)*sizeof(SpatialPack);f.close();
    if(!ok){SD.remove(tmp);return false;}
    if(SD.exists(active_index_path)&&!SD.remove(active_index_path)){SD.remove(tmp);return false;}return SD.rename(tmp,active_index_path);
}
bool load_active_index(const Scope& s,const LayerRules* rules,const LibraryIndex& library,SpatialIndex& out){
    if(!valid_scope(s)||library.count>library_limit)return false;
    auto fingerprint=active_fingerprint(s,rules,library);
    if(read_active_index(fingerprint,out))return true;
    if(!build_active_index(s,rules,library,out))return false;
    write_active_index(fingerprint,out);return true;
}
}
