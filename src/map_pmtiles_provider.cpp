#include "map_pmtiles_provider.h"
#include "pmtiles_reader.h"
#include "map_archive.h"
#include "map_catalog.h"
#include "map_attribution.h"
#include <cstring>
#include "map_png_decoder.h"
#include "storage_manager.h"
#include "memory_manager.h"
#include <SD.h>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
using namespace pmtiles;
struct CachedDirectory {Range range{};Entry* entries=nullptr;size_t count=0,bytes=0;uint32_t age=0;char name[scope_path_capacity]{};};
constexpr size_t cache_budget=512*1024;
CachedDirectory* dirs=nullptr;
constexpr unsigned dir_slots=6;
uint32_t cache_generation=0,cache_epoch=0,clock=0;
bool cache_enabled=false;
DirectoryCacheStats stats;
ArchiveValidation validation;
char cache_name[scope_path_capacity]{};
const char* resolve(const char* name,char* buf){if(name)return name;selected_map(buf,map_name_capacity);return buf;}
bool exists_named(const char* name){if(!valid_map_name(name))return false;char path[112];std::snprintf(path,sizeof(path),"/map/%s",name);if(SD.exists(path))return true;std::snprintf(path,sizeof(path),"/map/%s.parts",name);return SD.exists(path);}
void evict(CachedDirectory& d){if(d.entries){std::free(d.entries);stats.bytes-=d.bytes;}d=CachedDirectory{};}
void reset_cache(){if(dirs){for(unsigned i=0;i<dir_slots;++i)evict(dirs[i]);std::free(dirs);dirs=nullptr;}stats=DirectoryCacheStats{};clock=0;cache_enabled=false;validation=ArchiveValidation{};cache_name[0]=0;}
CachedDirectory* cached(Range range){if(cache_enabled&&dirs)for(unsigned i=0;i<dir_slots;++i){auto& d=dirs[i];if(d.entries&&!std::strcmp(d.name,cache_name)&&d.range.offset==range.offset&&d.range.length==range.length){d.age=++clock;++stats.hits;return &d;}}return nullptr;}
void retain(Range range,Entry* entries,size_t count,size_t bytes){
    if(!cache_enabled||bytes>cache_budget){std::free(entries);return;}
#ifndef TWATCH_SIMULATOR
    // Directory cache is optional; never retain a new entry under pressure.
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<3*tile_bytes){if(dirs)for(unsigned i=0;i<dir_slots;++i)evict(dirs[i]);std::free(entries);return;}
#endif
    if(!dirs){auto* mem=storage_allocate(dir_slots*sizeof(CachedDirectory));if(!mem){std::free(entries);return;}dirs=static_cast<CachedDirectory*>(mem);for(unsigned i=0;i<dir_slots;++i)new(dirs+i) CachedDirectory{};}
    auto oldest=[]()->CachedDirectory*{
        CachedDirectory* result=nullptr;
        for(unsigned i=0;i<dir_slots;++i)if(dirs[i].entries&&(!result||dirs[i].age<result->age))result=&dirs[i];
        return result;
    };
    while(bytes>cache_budget-stats.bytes){auto* d=oldest();if(!d)break;evict(*d);}
    CachedDirectory* slot=nullptr;
    for(unsigned i=0;i<dir_slots;++i)if(!dirs[i].entries){slot=&dirs[i];break;}
    if(!slot)slot=oldest();
    if(!slot){std::free(entries);return;}
    evict(*slot);
    *slot={range,entries,count,bytes,++clock};std::snprintf(slot->name,sizeof(slot->name),"%s",cache_name);stats.bytes+=bytes;
}
void ensure_identity(const char* name){
    if(cache_enabled&&std::strcmp(cache_name,name)){
        validation=ArchiveValidation{};
        std::snprintf(cache_name,sizeof(cache_name),"%s",name);
    }
}
bool header(Archive& file,Header& h){
    uint8_t buf[header_bytes];
    return file.read(0,buf,sizeof(buf))&&parse_header(buf,sizeof(buf),file.size(),h);
}
bool supported(const Header& h){
    return (h.tile_type==2||h.tile_type==1)&&(h.tile_compression==1||h.tile_compression==2)&&
           (h.internal_compression==1||h.internal_compression==2)&&h.min_zoom<=max_zoom;
}
TileStatus read_blob(Archive& file,Range range,size_t limit,uint8_t*& data,size_t& bytes){
    data=nullptr;bytes=0;
    if(!range.length||range.length>limit)return TileStatus::Invalid;
    const size_t n=size_t(range.length);
    auto* buf=static_cast<uint8_t*>(storage_allocate(n));
    if(!buf)return TileStatus::Retry;
    if(!file.read(range.offset,buf,n)){std::free(buf);return TileStatus::Retry;}
    data=buf;bytes=n;return TileStatus::Ready;
}
TileStatus read_section(Archive& file,Range range,uint8_t compression,size_t limit,uint8_t*& data,size_t& bytes){
    auto status=read_blob(file,range,limit,data,bytes);
    if(status!=TileStatus::Ready||compression==1)return status;
    if(compression!=2){std::free(data);data=nullptr;bytes=0;return TileStatus::Invalid;}
    uint8_t* inflated=nullptr;size_t size=0;
    status=inflate_gzip(data,bytes,limit,inflated,size);
    std::free(data);data=inflated;bytes=size;return status;
}
TileStatus lookup(Archive& file,const Header& h,uint64_t id,Range& tile){
    Range dir=h.root;
    for(unsigned depth=0;depth<4;++depth){
        Entry entry{};bool found=false;
        if(auto* hit=cached(dir)){
            if(const auto* match=find_entry(hit->entries,hit->count,id)){entry=*match;found=true;}
        }else{
            if(cache_enabled)++stats.misses;
            uint8_t* data=nullptr;size_t bytes=0;
            auto status=read_section(file,dir,h.internal_compression,max_directory_bytes,data,bytes);
            if(status!=TileStatus::Ready)return status;
            size_t capacity=0;
            if(!directory_count(data,bytes,capacity)){std::free(data);return TileStatus::Invalid;}
            const size_t alloc=capacity*sizeof(Entry);
            const size_t actual=alloc<1024?1024:alloc;
            auto* entries=static_cast<Entry*>(storage_allocate(actual));
            if(!entries){std::free(data);return TileStatus::Retry;}
            for(size_t i=0;i<capacity;++i)new(entries+i) Entry{};
            size_t count=0;
            const bool decoded=decode_directory(data,bytes,entries,capacity,count);
            std::free(data);
            if(!decoded){std::free(entries);return TileStatus::Invalid;}
            if(const auto* match=find_entry(entries,count,id)){entry=*match;found=true;}
            retain(dir,entries,count,actual);
        }
        if(!found)return TileStatus::Missing;
        Range next;
        if(!within(entry.run?h.tiles:h.leaves,entry.offset,entry.length,next))return TileStatus::Invalid;
        if(entry.run){tile=next;return TileStatus::Ready;}
        // Cyclic pointers and pathological nesting cannot monopolize the worker.
        if(next.offset==dir.offset&&next.length==dir.length)return TileStatus::Invalid;
        dir=next;
    }
    return TileStatus::Invalid;
}
}
void clear_pmtiles_cache(){reset_cache();}
void begin_pmtiles_cache(uint32_t generation,uint32_t epoch){
    if(!cache_enabled||cache_generation!=generation||cache_epoch!=epoch){reset_cache();cache_generation=generation;cache_epoch=epoch;cache_enabled=true;}
}
DirectoryCacheStats pmtiles_cache_stats(){return stats;}
bool read_map_attribution(char* out,size_t capacity,const char* requested,bool include_legacy){
    char buf[map_name_capacity];const char* name=resolve(requested,buf);ensure_identity(name);
    if(!out||!capacity)return false;out[0]=0;
    bool metadata_read=false;
    Archive file;Header h;
    if((valid_archive_path(name)?file.open_path(name,cache_enabled?&validation:nullptr):file.open_named(name,cache_enabled?&validation:nullptr))&&header(file,h)&&supported(h)){
        uint8_t* data=nullptr;size_t bytes=0;
        if(!h.metadata.length)metadata_read=true;
        else if(read_section(file,h.metadata,h.internal_compression,max_directory_bytes,data,bytes)==TileStatus::Ready){
            metadata_read=true;extract_attribution(data,bytes,out,capacity);std::free(data);
        }
    }
    file.close();
    if(!include_legacy)return metadata_read;
    const auto legacy=legacy_png_provider().metadata();
    if(legacy.attribution[0]&&std::strcmp(out,legacy.attribution)){
        const size_t n=std::strlen(out);
        if(n<capacity-1)std::snprintf(out+n,capacity-n,"%s%s",n?" | ":"",legacy.attribution);
    }
    return metadata_read||out[0]!=0;
}
Metadata pmtiles_metadata(const char* requested){
    char buf[map_name_capacity];const char* name=resolve(requested,buf);
    Metadata meta;
    Archive file;if(!file.open_named(name))return meta;
    Header h;const bool ok=header(file,h)&&supported(h);file.close();if(!ok)return meta;
    meta.min_zoom=h.min_zoom;meta.max_zoom=h.max_zoom>max_zoom?max_zoom:h.max_zoom;
    for(int z=meta.min_zoom;z<=meta.max_zoom;++z)meta.zoom_levels|=1u<<z;
    if(h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180){
        meta.has_region=true;meta.region={h.center_lat,h.center_lon};
    }
    return meta;
}
TileStatus read_pmtiles_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding,const char* requested){
    char buf[map_name_capacity];const char* name=resolve(requested,buf);
    data=nullptr;bytes=0;
    uint64_t id=0;if(!tile_id(key.z,key.x,key.y,id))return TileStatus::Invalid;
    Archive file;
    if(!valid_map_name(name)&&!valid_archive_path(name))return TileStatus::Missing;
    ensure_identity(name);
    if(!(valid_archive_path(name)?file.open_path(name,cache_enabled?&validation:nullptr):file.open_named(name,cache_enabled?&validation:nullptr)))return (valid_archive_path(name)||exists_named(name))?TileStatus::Invalid:TileStatus::Missing;
    Header h;
    if(!header(file,h)||!supported(h)||(!encoding&&h.tile_type!=2)){file.close();return TileStatus::Invalid;}
    if(key.z<h.min_zoom||key.z>h.max_zoom){file.close();return TileStatus::Missing;}
    Range tile;auto status=lookup(file,h,id,tile);
    if(status==TileStatus::Ready)status=read_section(file,tile,h.tile_compression,max_png_bytes,data,bytes);
    if(status==TileStatus::Ready&&encoding)*encoding=h.tile_type==1?TileEncoding::MVT:TileEncoding::PNG;
    file.close();return status;
}
Metadata offline_metadata(){
    if(!SD.exists("/map"))return Metadata{};
    const auto packed=pmtiles_metadata();
    auto legacy=legacy_png_provider().metadata();
    legacy.zoom_levels|=packed.zoom_levels;
    if(legacy.zoom_levels){
        for(int z=0;z<=max_zoom;++z)if(legacy.zoom_levels&(1u<<z)){legacy.min_zoom=z;break;}
        for(int z=max_zoom;z>=0;--z)if(legacy.zoom_levels&(1u<<z)){legacy.max_zoom=z;break;}
    }
    if(packed.has_region){legacy.region=packed.region;legacy.has_region=true;}
    return legacy;
}
bool offline_available(){return pmtiles_metadata().zoom_levels||legacy_png_provider().available();}
TileStatus read_offline_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding,const char* requested){
    char buf[map_name_capacity];const char* name=resolve(requested,buf);
    if(encoding)*encoding=TileEncoding::PNG;
    if(exists_named(name)){
        const auto result=read_pmtiles_tile(key,data,bytes,encoding,name);
        if(result==TileStatus::Ready||result==TileStatus::Retry)return result;
        // Missing, invalid or unsupported archives must not hide legacy tiles.
    }
    return legacy_png_provider().read_tile(key,data,bytes);
}
}
