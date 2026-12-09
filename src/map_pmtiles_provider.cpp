#include "map_pmtiles_provider.h"
#include "pmtiles_reader.h"
#include "map_png_decoder.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
using namespace pmtiles;
bool read_exact(File& f,uint64_t offset,uint8_t* dest,size_t bytes){
    if(offset>UINT32_MAX||uint64_t(bytes)>uint64_t(UINT32_MAX)-offset||!f.seek(uint32_t(offset)))return false;
    while(bytes){
        const size_t n=bytes>4096?4096:bytes;
        const size_t got=f.read(dest,n);
        if(!got||got>n)return false;dest+=got;bytes-=got;
    }return true;
}
bool header(File& file,Header& h){
    uint8_t buf[header_bytes];
    return read_exact(file,0,buf,sizeof(buf))&&parse_header(buf,sizeof(buf),file.size(),h);
}
bool supported(const Header& h){
    return h.tile_type==2&&(h.tile_compression==1||h.tile_compression==2)&&
           (h.internal_compression==1||h.internal_compression==2)&&h.min_zoom<=max_zoom;
}
TileStatus read_blob(File& file,Range range,size_t limit,uint8_t*& data,size_t& bytes){
    data=nullptr;bytes=0;
    if(!range.length||range.length>limit)return TileStatus::Invalid;
    const size_t n=size_t(range.length);
    auto* buf=static_cast<uint8_t*>(storage_allocate(n<1024?1024:n));
    if(!buf)return TileStatus::Retry;
    if(!read_exact(file,range.offset,buf,n)){std::free(buf);return TileStatus::Retry;}
    data=buf;bytes=n;return TileStatus::Ready;
}
TileStatus read_section(File& file,Range range,uint8_t compression,size_t limit,uint8_t*& data,size_t& bytes){
    auto status=read_blob(file,range,limit,data,bytes);
    if(status!=TileStatus::Ready||compression==1)return status;
    if(compression!=2){std::free(data);data=nullptr;bytes=0;return TileStatus::Invalid;}
    uint8_t* inflated=nullptr;size_t size=0;
    status=inflate_gzip(data,bytes,limit,inflated,size);
    std::free(data);data=inflated;bytes=size;return status;
}
TileStatus lookup(File& file,const Header& h,uint64_t id,Range& tile){
    Range dir=h.root;
    for(unsigned depth=0;depth<4;++depth){
        uint8_t* data=nullptr;size_t bytes=0;
        auto status=read_section(file,dir,h.internal_compression,max_directory_bytes,data,bytes);
        if(status!=TileStatus::Ready)return status;
        // Four varints per entry minimum, so no need to allocate for more.
        const size_t capacity=(bytes-1)/4<max_entries?(bytes-1)/4:max_entries;
        if(!capacity){std::free(data);return TileStatus::Invalid;}
        const size_t alloc=capacity*sizeof(Entry);
        auto* entries=static_cast<Entry*>(storage_allocate(alloc<1024?1024:alloc));
        if(!entries){std::free(data);return TileStatus::Retry;}
        for(size_t i=0;i<capacity;++i)new(entries+i) Entry{};
        size_t count=0;
        const bool decoded=decode_directory(data,bytes,entries,capacity,count);
        std::free(data);
        const Entry* match=decoded?find_entry(entries,count,id):nullptr;
        const bool found=match!=nullptr;
        Entry entry{};if(found)entry=*match;
        std::free(entries);
        if(!decoded)return TileStatus::Invalid;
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
Metadata pmtiles_metadata(){
    Metadata meta;
    auto file=SD.open(pmtiles_path,FILE_READ);if(!file)return meta;
    Header h;const bool ok=header(file,h)&&supported(h);file.close();if(!ok)return meta;
    meta.min_zoom=h.min_zoom;meta.max_zoom=h.max_zoom>max_zoom?max_zoom:h.max_zoom;
    for(int z=meta.min_zoom;z<=meta.max_zoom;++z)meta.zoom_levels|=1u<<z;
    if(h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180){
        meta.has_region=true;meta.region={h.center_lat,h.center_lon};
    }
    return meta;
}
TileStatus read_pmtiles_tile(TileKey key,uint8_t*& data,size_t& bytes){
    data=nullptr;bytes=0;
    uint64_t id=0;if(!tile_id(key.z,key.x,key.y,id))return TileStatus::Invalid;
    auto file=SD.open(pmtiles_path,FILE_READ);
    if(!file)return TileStatus::Missing;
    Header h;
    if(!header(file,h)||!supported(h)){file.close();return TileStatus::Invalid;}
    if(key.z<h.min_zoom||key.z>h.max_zoom){file.close();return TileStatus::Missing;}
    Range tile;auto status=lookup(file,h,id,tile);
    if(status==TileStatus::Ready)status=read_section(file,tile,h.tile_compression,max_png_bytes,data,bytes);
    file.close();return status;
}
Metadata offline_metadata(){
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
TileStatus read_offline_tile(TileKey key,uint8_t*& data,size_t& bytes){
    if(SD.exists(pmtiles_path)){
        const auto result=read_pmtiles_tile(key,data,bytes);
        if(result==TileStatus::Ready||result==TileStatus::Retry)return result;
        // Missing, invalid or unsupported archives must not hide legacy tiles.
    }
    return legacy_png_provider().read_tile(key,data,bytes);
}
}
