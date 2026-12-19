#include "map_pmtiles_provider.h"
#include "pmtiles_reader.h"
#include "map_archive.h"
#include "map_catalog.h"
#include "map_vector_tile.h"
#include "map_attribution.h"
#include <cstring>
#include "map_png_decoder.h"
#include "storage_manager.h"
#include "memory_manager.h"
#include <SD.h>
#include <Arduino.h>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
using namespace pmtiles;
struct CachedDirectory {Range range{};Entry* entries=nullptr;size_t count=0,bytes=0;uint32_t age=0;bool root=false;char name[scope_path_capacity]{};};
constexpr size_t cache_budget=512*1024;
CachedDirectory* dirs=nullptr;
constexpr unsigned dir_slots=6;
uint32_t cache_generation=0,cache_epoch=0,clock=0;
bool cache_enabled=false;
DirectoryCacheStats stats;
ArchiveValidation validation;
struct HeaderSlot {
    char name[scope_path_capacity]{};
    uint64_t size=0;
    uint32_t age=0;
    Header value{};
};
struct Session {
    HeaderSlot headers[3]{};
    char path[scope_path_capacity]{};
    TileKey key{};
    uint8_t* payload=nullptr;
    size_t length=0;
    uint8_t compression=0;
    TileEncoding encoding=TileEncoding::PNG;
};
Session* session=nullptr;
void drop_payload(){
    if(session){std::free(session->payload);session->payload=nullptr;}
}
bool room(){
#ifndef TWATCH_SIMULATOR
    return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)>=4*tile_bytes;
#else
    return true;
#endif
}
char cache_name[scope_path_capacity]{};
const char* resolve(const char* name,char* buf){if(name)return name;selected_map(buf,map_name_capacity);return buf;}
bool exists_named(const char* name){if(!valid_map_name(name))return false;char path[112];std::snprintf(path,sizeof(path),"/map/%s",name);if(SD.exists(path))return true;std::snprintf(path,sizeof(path),"/map/%s.parts",name);return SD.exists(path);}
void evict(CachedDirectory& d){if(d.entries){std::free(d.entries);stats.bytes-=d.bytes;}d=CachedDirectory{};}
void reset_cache(){drop_payload();std::free(session);session=nullptr;if(dirs){for(unsigned i=0;i<dir_slots;++i)evict(dirs[i]);std::free(dirs);dirs=nullptr;}stats=DirectoryCacheStats{};clock=0;cache_enabled=false;validation=ArchiveValidation{};cache_name[0]=0;}
CachedDirectory* cached(Range range){if(cache_enabled&&dirs)for(unsigned i=0;i<dir_slots;++i){auto& d=dirs[i];if(d.entries&&!std::strcmp(d.name,cache_name)&&d.range.offset==range.offset&&d.range.length==range.length){d.age=++clock;++stats.hits;if(d.root)++stats.root_hits;else ++stats.leaf_hits;return &d;}}return nullptr;}
void retain(Range range,Entry* entries,size_t count,size_t bytes,bool root){
    if(!cache_enabled||bytes>cache_budget){std::free(entries);return;}
#ifndef TWATCH_SIMULATOR
    // Directory cache is optional; never retain a new entry under pressure.
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<3*tile_bytes){if(dirs)for(unsigned i=0;i<dir_slots;++i)evict(dirs[i]);std::free(entries);return;}
#endif
    if(!root&&dirs){
        // Avoid evicting this archive's root for a leaf that cannot coexist
        // with it. The decoded leaf already served the current lookup.
        for(unsigned i=0;i<dir_slots;++i){
            if(dirs[i].root&&!std::strcmp(dirs[i].name,cache_name)&&bytes>cache_budget-dirs[i].bytes){
                std::free(entries);return;
            }
        }
    }
    if(!dirs){auto* mem=storage_allocate(dir_slots*sizeof(CachedDirectory));if(!mem){std::free(entries);return;}dirs=static_cast<CachedDirectory*>(mem);for(unsigned i=0;i<dir_slots;++i)new(dirs+i) CachedDirectory{};}
    auto oldest=[]()->CachedDirectory*{
        CachedDirectory* result=nullptr;
        for(unsigned i=0;i<dir_slots;++i)if(dirs[i].entries&&(!result||(result->root&&!dirs[i].root)||(result->root==dirs[i].root&&dirs[i].age<result->age)))result=&dirs[i];
        return result;
    };
    while(bytes>cache_budget-stats.bytes){auto* d=oldest();if(!d)break;evict(*d);}
    CachedDirectory* slot=nullptr;
    for(unsigned i=0;i<dir_slots;++i)if(!dirs[i].entries){slot=&dirs[i];break;}
    if(!slot)slot=oldest();
    if(!slot){std::free(entries);return;}
    evict(*slot);
    *slot={range,entries,count,bytes,++clock,root};std::snprintf(slot->name,sizeof(slot->name),"%s",cache_name);stats.bytes+=bytes;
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
bool session_header(Archive& file,Header& h){
    if(!cache_enabled)return header(file,h);
    if(!session&&room()){
        auto* mem=storage_allocate(sizeof(Session));
        if(mem)session=new(mem) Session{};
    }
    if(!session)return header(file,h);
    HeaderSlot* oldest=&session->headers[0];
    for(auto& slot:session->headers){
        if(slot.size==file.size()&&!std::strcmp(slot.name,cache_name)){
            h=slot.value;slot.age=++clock;++stats.header_hits;return true;
        }
        if(slot.age<oldest->age)oldest=&slot;
    }
    if(!header(file,h))return false;
    std::snprintf(oldest->name,sizeof(oldest->name),"%s",cache_name);
    oldest->size=file.size();oldest->age=++clock;oldest->value=h;
    return true;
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
TileStatus unpack(uint8_t compression,size_t limit,uint8_t*& data,size_t& bytes){
    if(compression==1)return TileStatus::Ready;
    if(compression!=2){std::free(data);data=nullptr;bytes=0;return TileStatus::Invalid;}
    uint8_t* inflated=nullptr;size_t size=0;
    auto status=inflate_gzip(data,bytes,limit,inflated,size);
    std::free(data);data=inflated;bytes=size;return status;
}
TileStatus read_section(Archive& file,Range range,uint8_t compression,size_t limit,uint8_t*& data,size_t& bytes){
    auto status=read_blob(file,range,limit,data,bytes);
    return status==TileStatus::Ready?unpack(compression,limit,data,bytes):status;
}
TileStatus lookup(Archive& file,const Header& h,uint64_t id,Range& tile,bool cached_only=false){
    Range dir=h.root;
    for(unsigned depth=0;depth<4;++depth){
        Entry entry{};bool found=false;
        if(auto* hit=cached(dir)){
            if(const auto* match=find_entry(hit->entries,hit->count,id)){entry=*match;found=true;}
        }else{
            if(cached_only)return TileStatus::Missing;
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
            retain(dir,entries,count,actual,depth==0);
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
TileStatus validate_sample(Archive& file,const pmtiles::Header& h,const pmtiles::Entry& first,unsigned position){
    auto entry=first;
    for(unsigned depth=0;depth<4;++depth){
        const auto st=storage_stats();
        if(!st.media||st.usb_handover_pending||st.usb_owned)return TileStatus::Cancelled;
        pmtiles::Range range;
        if(!pmtiles::within(entry.run?h.tiles:h.leaves,entry.offset,entry.length,range))return TileStatus::Invalid;
        uint8_t* data=nullptr;size_t n=0;
        auto status=read_section(file,range,entry.run?h.tile_compression:h.internal_compression,
                                 entry.run?max_png_bytes:pmtiles::max_directory_bytes,data,n);
        if(status!=TileStatus::Ready)return status;
        if(entry.run){
            if(h.tile_type==1)status=mvt::visit({data,n},nullptr,nullptr)?TileStatus::Ready:TileStatus::Invalid;
            else {uint16_t* pixels=nullptr;status=decode_png(data,n,pixels);std::free(pixels);}
            std::free(data);return status;
        }
        size_t count=0;
        if(!pmtiles::directory_count(data,n,count)){std::free(data);return TileStatus::Invalid;}
        auto* list=static_cast<pmtiles::Entry*>(storage_allocate(count*sizeof(pmtiles::Entry)));
        if(!list){std::free(data);return TileStatus::Retry;}
        for(size_t i=0;i<count;++i)new(list+i) pmtiles::Entry{};
        size_t actual=0;
        bool ok=pmtiles::decode_directory(data,n,list,count,actual)&&actual;
        if(ok)entry=list[position==0?0:position==1?actual/2:actual-1];
        std::free(list);std::free(data);
        if(!ok)return TileStatus::Invalid;
    }
    return TileStatus::Invalid;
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
    if((valid_archive_read_path(name)?file.open_path(name,cache_enabled?&validation:nullptr):file.open_named(name,cache_enabled?&validation:nullptr))&&session_header(file,h)&&supported(h)){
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
TileStatus read_pmtiles_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding,const char* requested,const TileKey* next,bool* missing_source){
    char buf[map_name_capacity];const char* name=resolve(requested,buf);
    data=nullptr;bytes=0;
    uint64_t id=0;if(!tile_id(key.z,key.x,key.y,id))return TileStatus::Invalid;
    Archive file(missing_source!=nullptr);
    if(missing_source)*missing_source=false;
    struct MissingReport {const Archive& file;bool* out;~MissingReport(){if(out)*out=file.missing_source();}} report{file,missing_source};
    if(!valid_map_name(name)&&!valid_archive_read_path(name))return TileStatus::Missing;
    ensure_identity(name);
    if(session&&session->payload&&!room())drop_payload();
    if(session&&session->payload&&session->key==key&&!std::strcmp(session->path,name)&&
       (encoding||session->encoding==TileEncoding::PNG)){
        data=session->payload;session->payload=nullptr;bytes=session->length;
        if(encoding)*encoding=session->encoding;
        ++stats.paired;
        uint32_t started=millis();
        auto status=unpack(session->compression,max_png_bytes,data,bytes);
        stats.inflate_ms+=millis()-started;
        return status;
    }
    uint32_t started=millis();
    ++stats.opens;
    if(!(valid_archive_read_path(name)?file.open_path(name,cache_enabled?&validation:nullptr):file.open_named(name,cache_enabled?&validation:nullptr)))return (valid_archive_read_path(name)||exists_named(name))?TileStatus::Invalid:TileStatus::Missing;
    Header h;
    if(!session_header(file,h)||!supported(h)||(!encoding&&h.tile_type!=2))return TileStatus::Invalid;
    stats.open_ms+=millis()-started;
    if(key.z<h.min_zoom||key.z>h.max_zoom)return TileStatus::Missing;
    started=millis();
    Range tile;auto status=lookup(file,h,id,tile);
    stats.directory_ms+=millis()-started;
    if(status!=TileStatus::Ready)return status;
    started=millis();
    status=read_blob(file,tile,max_png_bytes,data,bytes);
    stats.read_ms+=millis()-started;
    if(status!=TileStatus::Ready)return status;
    started=millis();
    status=unpack(h.tile_compression,max_png_bytes,data,bytes);
    stats.inflate_ms+=millis()-started;
    if(status!=TileStatus::Ready)return status;
    const auto type=h.tile_type==1?TileEncoding::MVT:TileEncoding::PNG;
    if(encoding)*encoding=type;
    // Visible tiles are ranked by screen distance, not archive order.
    // Reuse the same lease in either direction, under the same gap/size caps.
    // Never retain a File between storage jobs or fetch another directory here.
    if(next&&session&&next->z==key.z&&*next!=key&&room()){
        const auto st=storage_stats();
        uint64_t other=0;Range r{};
        if(st.accepting&&!st.pending&&!st.usb_handover_pending&&!st.upload_reserved&&
           tile_id(next->z,next->x,next->y,other)&&lookup(file,h,other,r,true)==TileStatus::Ready&&r.length<=65536){
            const bool same=r.offset==tile.offset && r.length==tile.length;
            const bool ahead=r.offset>=tile.offset+tile.length && r.offset-(tile.offset+tile.length)<=65536;
            const bool behind=tile.offset>=r.offset+r.length && tile.offset-(r.offset+r.length)<=65536;
            if(!ahead && !behind && !(same && bytes<=65536))return status;
            drop_payload();
            started=millis();
            if(same){
                // Repeated tile IDs can point to the very same compressed bytes.
                // Copy the decoded payload so neither job borrows the other's memory.
                session->payload=static_cast<uint8_t*>(storage_allocate(bytes));
                if(session->payload)std::memcpy(session->payload,data,bytes);
                session->length=bytes;
            }else{
                read_blob(file,r,65536,session->payload,session->length);
            }
            if(session->payload){
                session->key=*next;session->compression=same?1:h.tile_compression;session->encoding=type;
                std::snprintf(session->path,sizeof(session->path),"%s",name);
            }
            stats.read_ms+=millis()-started;
        }
    }
    return status;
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
TileStatus read_offline_tile(TileKey key,uint8_t*& data,size_t& bytes,TileEncoding* encoding,const char* requested,bool* legacy_used){
    if(legacy_used)*legacy_used=false;
    char buf[map_name_capacity];const char* name=resolve(requested,buf);
    if(encoding)*encoding=TileEncoding::PNG;
    if(exists_named(name)){
        const auto result=read_pmtiles_tile(key,data,bytes,encoding,name);
        if(result==TileStatus::Ready||result==TileStatus::Retry)return result;
        // Missing, invalid or unsupported archives must not hide legacy tiles.
    }
    if(legacy_used)*legacy_used=true;
    if(encoding)*encoding=TileEncoding::PNG;
    return legacy_png_provider().read_tile(key,data,bytes);
}
}
