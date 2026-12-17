#include "map_pack_manager.h"
#include "diagnostic_log.h"
#include "map_archive.h"
#include "map_pmtiles_provider.h"
#include "pmtiles_reader.h"
#include "map_png_decoder.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
constexpr unsigned max_parts=128;
constexpr size_t component_capacity=scope_path_capacity+16;
void component(const char* base,int index,char* out){
    if(index<0)std::snprintf(out,component_capacity,"%s.parts",base);
    else std::snprintf(out,component_capacity,"%s.%03d",base,index);
}
bool file_exists(const char* p){return SD.exists(p);}
bool is_directory(const char* p){
#ifdef TWATCH_SIMULATOR
    return sim_sd_dirs.count(p)!=0;
#else
    auto f=SD.open(p,FILE_READ);bool result=f&&f.isDirectory();f.close();return result;
#endif
}
bool result(PackOutcome& out,bool ok,const char* message){out.success=ok;std::snprintf(out.message,sizeof(out.message),"%s",message);return ok;}
bool inspect(const char* path,PackDetails& d,bool sample=false){
    Archive a;if(!a.open_path(path))return false;
    d.bytes=a.size();d.split=a.is_split();d.parts=a.part_count();
    uint8_t header[pmtiles::header_bytes];pmtiles::Header h;
    if(!a.read(0,header,sizeof(header))||!pmtiles::parse_header(header,sizeof(header),a.size(),h))return false;
    d.tile_type=h.tile_type;d.min_zoom=h.min_zoom;d.max_zoom=h.max_zoom;
    d.west=h.west;d.south=h.south;d.east=h.east;d.north=h.north;d.bounds=h.has_bounds;
    d.compatible=(h.tile_type==1||h.tile_type==2)&&(h.internal_compression==1||h.internal_compression==2)&&(h.tile_compression==1||h.tile_compression==2)&&h.min_zoom<=max_zoom;
    if(!d.compatible||h.root.length>pmtiles::max_directory_bytes)return true;
    size_t n=size_t(h.root.length);
    auto* buf=static_cast<uint8_t*>(storage_allocate(n<1024?1024:n));if(!buf)return false;
    if(!a.read(h.root.offset,buf,n)){std::free(buf);return false;}
    if(h.internal_compression==2){
        uint8_t* decoded=nullptr;size_t length=0;auto status=inflate_gzip(buf,n,pmtiles::max_directory_bytes,decoded,length);
        std::free(buf);if(status!=TileStatus::Ready)return false;buf=decoded;n=length;
    }
    pmtiles::Entry samples[3]{};unsigned total=0;
    size_t count=0;
    if(pmtiles::directory_count(buf,n,count)){
        const size_t bytes=count*sizeof(pmtiles::Entry);
        auto* entries=static_cast<pmtiles::Entry*>(storage_allocate(bytes<1024?1024:bytes));
        if(entries){
            for(size_t i=0;i<count;++i)new(entries+i) pmtiles::Entry{};
            size_t actual=0;d.root_valid=pmtiles::decode_directory(buf,n,entries,count,actual);
            for(size_t i=0;d.root_valid&&i<actual;++i){pmtiles::Range range;d.root_valid=pmtiles::within(entries[i].run?h.tiles:h.leaves,entries[i].offset,entries[i].length,range);}
            if(sample&&d.root_valid&&actual){
                samples[total++]=entries[0];
                if(actual>2)samples[total++]=entries[actual/2];
                if(actual>1)samples[total++]=entries[actual-1];
            }
            std::free(entries);
        }
    }
    std::free(buf);
    for(unsigned i=0;i<total;++i){
        const auto status=validate_sample(a,h,samples[i],i+1==total?2:i);
        ++d.sampled;
        if(status==TileStatus::Ready)++d.passed;
        if(status==TileStatus::Cancelled||status==TileStatus::Retry)break;
    }
    return true;
}
bool destination_clear(const char* dest){
    if(file_exists(dest))return false;char path[component_capacity];component(dest,-1,path);if(file_exists(path))return false;
    for(unsigned i=0;i<max_parts;++i){component(dest,int(i),path);if(file_exists(path))return false;}return true;
}
bool same_parent(const char* a,const char* b){
    size_t n=size_t(std::strrchr(a,'/')-a);return n==size_t(std::strrchr(b,'/')-b)&&!std::strncmp(a,b,n);
}
}
bool manage_pack(const PackOperation& op,PackOutcome& out){
    out=PackOutcome{};
    if(!std::memchr(op.source,0,sizeof(op.source))||!valid_archive_path(op.source))return result(out,false,"Invalid map path.");
    const char* src=op.source;const char* dst=op.destination;
    if(op.action==PackAction::Inspect){
        bool ok=inspect(src,out.details,true);
        if(out.details.sampled!=out.details.passed)CALLISTO_LOG(ToolId::Map,Warning,MapSampleFailed);
        return result(out,ok,ok?(out.details.compatible?(out.details.root_valid?"Header and root directory verified.":"Root directory could not be verified."):"Unsupported map encoding."):"Archive missing, damaged or unreadable.");
    }
    if(op.action!=PackAction::Import&&op.action!=PackAction::Rename&&op.action!=PackAction::Delete)return result(out,false,"Unknown operation.");
    char manifest[component_capacity];component(src,-1,manifest);
    const bool plain=file_exists(src),split=file_exists(manifest);
    if(plain==split)return result(out,false,"Missing or ambiguous map pack; use SD Manager.");
    if(plain&&is_directory(src))return result(out,false,"Map path is a directory.");
    unsigned parts=0;
    if(split){
        Archive a;if(!a.open_path(src)||!a.is_split())return result(out,false,"Incomplete split pack; use SD Manager.");
        parts=a.part_count();
        char part[component_capacity];for(unsigned i=0;i<parts;++i){component(src,int(i),part);if(is_directory(part))return result(out,false,"Split component is a directory.");}
    }
    if(op.action==PackAction::Delete){
        // Remove manifest first so partially removed packs cannot be opened.
        if(plain){out.changed=SD.remove(src);if(out.changed)notify_map_change(src);return result(out,out.changed,out.changed?"Map deleted.":"Delete failed.");}
        if(!SD.remove(manifest))return result(out,false,"Cannot remove split manifest.");
        out.changed=true;notify_map_change(src);bool ok=true;char path[component_capacity];
        for(unsigned i=0;i<parts;++i){component(src,int(i),path);if(!SD.remove(path))ok=false;}
        return result(out,ok,ok?"Split map deleted.":"Manifest removed; remaining parts need SD Manager cleanup.");
    }
    if(!std::memchr(dst,0,sizeof(op.destination))||!valid_archive_path(dst)||!std::strcmp(src,dst))return result(out,false,"Invalid destination.");
    if(op.action==PackAction::Rename&&!same_parent(src,dst))return result(out,false,"Rename must stay in the same folder.");
    if(op.action==PackAction::Import){
        if(!map_inbox_path(src)||map_inbox_path(dst))return result(out,false,"Import requires a staged inbox source.");
        if(!inspect(src,out.details)||!out.details.compatible||!out.details.root_valid)return result(out,false,"Import requires a compatible verified header and root.");
    }
    char parent[scope_path_capacity];std::snprintf(parent,sizeof(parent),"%s",dst);*std::strrchr(parent,'/')=0;
    if(!is_directory(parent))return result(out,false,"Destination folder missing.");
    if(!destination_clear(dst))return result(out,false,"Destination already exists. No overwrite.");
    if(plain){out.changed=SD.rename(src,dst);if(out.changed){notify_map_change(src);notify_map_change(dst);}return result(out,out.changed,out.changed?"Map moved.":"Rename failed.");}
    char hidden[component_capacity];std::snprintf(hidden,sizeof(hidden),"%s.moving",src);
    if(file_exists(hidden)||!SD.rename(manifest,hidden))return result(out,false,"Cannot hide split manifest; check SD Manager.");
    out.changed=true;notify_map_change(src);notify_map_change(dst);unsigned moved=0;char from[component_capacity],to[component_capacity],target_manifest[component_capacity];
    for(;moved<parts;++moved){
        component(src,int(moved),from);component(dst,int(moved),to);
        if(!SD.rename(from,to))break;
    }
    component(dst,-1,target_manifest);
    if(moved==parts&&SD.rename(hidden,target_manifest))return result(out,true,"Split map moved.");
    bool restored=true;
    while(moved){--moved;component(dst,int(moved),from);component(src,int(moved),to);if(!SD.rename(from,to))restored=false;}
    if(restored)restored=SD.rename(hidden,manifest);
    return result(out,false,restored?"Move failed; source restored.":"Partial move; manifest hidden. Recover using SD Manager.");
}
}
