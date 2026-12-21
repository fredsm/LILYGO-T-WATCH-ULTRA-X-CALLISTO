#include "crash_history.h"
#include "diagnostic_log.h"
#include "map_library_index.h"
#include "map_archive.h"
#include "pmtiles_reader.h"
#include "storage_manager.h"
#include <SD.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include <initializer_list>
namespace maps {
namespace {
constexpr uint32_t magic=0x4d4c4331,version=4;
struct Header{uint32_t magic,version,record_size,count,flags,checksum;};
uint32_t hash(uint32_t h,const void* data,size_t size){
    auto* p=static_cast<const uint8_t*>(data);while(size--)h=(h^*p++)*16777619u;return h;
}
bool directory(const char* p){if(SD.exists(p))return true;return SD.mkdir(p);}
bool valid(const LibraryEntry& e){
    const auto& p=e.pack;
    if(!std::memchr(p.path,0,sizeof(p.path))||!map_data_path(p.path)||unsigned(e.kind)>unsigned(LayerKind::NativeTrack)||unsigned(e.status)>unsigned(LibraryStatus::Overlay)||unsigned(e.issue)>unsigned(FileIssue::Unsupported))return false;
    if(e.kind==LayerKind::Archive&&!valid_archive_read_path(p.path))return false;
    if(e.status==LibraryStatus::Compatible&&(e.issue!=FileIssue::None||e.kind!=LayerKind::Archive||(p.tile_type!=1&&p.tile_type!=2)||p.min_zoom>p.max_zoom||p.max_zoom>max_zoom))return false;
    return std::isfinite(p.west)&&std::isfinite(p.east)&&std::isfinite(p.south)&&std::isfinite(p.north)&&std::isfinite(p.area)&&std::isfinite(p.center_lat)&&std::isfinite(p.center_lon);
}
// Ordinary file identity uses length and small head/tail samples. A changed
// PMTiles header always invalidates metadata. This is not a full content hash.
bool file_identity(const char* path,uint32_t& identity){
    auto f=SD.open(path,FILE_READ);if(!f)return false;
    uint64_t size=f.size();uint8_t sample[128];size_t n=size<sizeof(sample)?size:sizeof(sample);
    uint32_t h=hash(2166136261u,&size,sizeof(size));
    if(f.read(sample,n)!=n){f.close();return false;}h=hash(h,sample,n);
    if(size>n){if(!f.seek(size-n)||f.read(sample,n)!=n){f.close();return false;}h=hash(h,sample,n);}
#ifndef TWATCH_SIMULATOR
    auto modified=f.getLastWrite();h=hash(h,&modified,sizeof(modified));
#endif
    f.close();identity=h;return true;
}
void inspect(const ScopedLayer& layer,LibraryEntry& e){
    e=LibraryEntry{};std::snprintf(e.pack.path,sizeof(e.pack.path),"%s",layer.path);e.kind=layer.kind;
    if(layer.issue!=FileIssue::None){e.issue=layer.issue;e.status=LibraryStatus::Unsupported;return;}
    auto skipped=[&](FileIssue issue){e.issue=issue;CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(issue));};
    if(layer.kind!=LayerKind::Archive){
        auto f=SD.open(layer.path,FILE_READ);if(!f){skipped(FileIssue::Unavailable);return;}
        e.bytes=f.size();uint8_t sample[128];auto n=f.read(sample,sizeof(sample));f.close();
        e.fingerprint=hash(hash(2166136261u,&e.bytes,sizeof(e.bytes)),sample,n>sizeof(sample)?0:n);
        if(n!=std::min<uint64_t>(e.bytes,sizeof(sample))){skipped(FileIssue::Unavailable);return;}
        e.status=LibraryStatus::Overlay;return;
    }
    Archive a;if(!a.open_path(layer.path)){skipped(FileIssue::InvalidData);return;}
    e.bytes=a.size();e.parts=a.part_count();uint8_t raw[pmtiles::header_bytes];pmtiles::Header h;
    if(!a.read(0,raw,sizeof(raw))){skipped(FileIssue::Unavailable);return;}
    e.fingerprint=hash(hash(2166136261u,&e.bytes,sizeof(e.bytes)),raw,sizeof(raw));
    if(!pmtiles::parse_header(raw,sizeof(raw),a.size(),h)){skipped(FileIssue::InvalidData);return;}
    auto& p=e.pack;p.tile_type=h.tile_type;p.min_zoom=h.min_zoom;p.max_zoom=std::min<int>(h.max_zoom,max_zoom);
    e.internal_compression=h.internal_compression;e.tile_compression=h.tile_compression;
    p.west=h.west;p.east=h.east;p.south=h.south;p.north=h.north;p.bounded=h.has_bounds;
    p.area=h.has_bounds?(h.north-h.south)*(h.east>=h.west?h.east-h.west:360+h.east-h.west):64801;
    p.center_lat=h.center_lat;p.center_lon=h.center_lon;
    p.has_center=h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180;
    e.status=(h.tile_type==1||h.tile_type==2)&&(h.internal_compression==1||h.internal_compression==2)&&(h.tile_compression==1||h.tile_compression==2)&&h.min_zoom<=max_zoom?LibraryStatus::Compatible:LibraryStatus::Unsupported;
    if(e.status==LibraryStatus::Unsupported)skipped(FileIssue::Unsupported);
}
}
bool possible_duplicate(const LibraryEntry& a,const LibraryEntry& b){
    return a.kind==LayerKind::Archive&&b.kind==LayerKind::Archive&&a.status==LibraryStatus::Compatible&&b.status==LibraryStatus::Compatible&&a.bytes==b.bytes&&a.fingerprint&&a.fingerprint==b.fingerprint&&a.pack.tile_type==b.pack.tile_type;
}
uint32_t library_fingerprint(const LibraryIndex& i){
    uint32_t h=hash(2166136261u,&i.count,sizeof(i.count));h=hash(h,&i.truncated,sizeof(i.truncated));
    for(unsigned j=0;j<i.count&&j<library_limit;++j)h=hash(h,&i.entries[j],sizeof(LibraryEntry));return h;
}
bool read_library_index(LibraryIndex& out){
    out.count=0;out.truncated=false;out.fingerprint=0;
    auto f=SD.open(library_index_path,FILE_READ);if(!f)return false;
    Header h{};bool ok=f.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&h.magic==magic&&h.version==version&&h.record_size==sizeof(LibraryEntry)&&h.count<=library_limit&&h.flags<=1&&f.size()==sizeof(h)+size_t(h.count)*sizeof(LibraryEntry);
    uint32_t sum=2166136261u;
    for(unsigned i=0;ok&&i<h.count;++i){auto& e=out.entries[i];ok=f.read(reinterpret_cast<uint8_t*>(&e),sizeof(e))==sizeof(e)&&valid(e);if(ok){sum=hash(sum,&e,sizeof(e));if(i&&std::strcmp(out.entries[i-1].pack.path,e.pack.path)>=0)ok=false;}}
    f.close();if(!ok||sum!=h.checksum)return false;
    out.count=h.count;out.truncated=h.flags;out.fingerprint=library_fingerprint(out);return true;
}
bool write_library_index(const LibraryIndex& index){
    if(index.count>library_limit||!directory("/maps")||!directory(map_index_root))return false;
    constexpr char temp[]="/maps/index/catalog.tmp";if(SD.exists(temp)&&!SD.remove(temp))return false;
    Header h{magic,version,sizeof(LibraryEntry),index.count,index.truncated?1u:0u,2166136261u};
    for(unsigned i=0;i<index.count;++i){if(!valid(index.entries[i]))return false;h.checksum=hash(h.checksum,&index.entries[i],sizeof(LibraryEntry));}
    auto f=SD.open(temp,FILE_WRITE);if(!f)return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h);
    for(unsigned i=0;ok&&i<index.count;++i)ok=f.write(reinterpret_cast<const uint8_t*>(&index.entries[i]),sizeof(LibraryEntry))==sizeof(LibraryEntry);
    f.flush();ok=ok&&f.size()==sizeof(h)+size_t(index.count)*sizeof(LibraryEntry);f.close();
    if(!ok){SD.remove(temp);return false;}
    if(SD.exists(library_index_path)&&!SD.remove(library_index_path)){SD.remove(temp);return false;}
    return SD.rename(temp,library_index_path);
}
bool refresh_library_index(LibraryIndex& out,bool force,LibraryRefreshStats* stats,const Scope* selected_scope,IndexContinue keep_going){
    crash_stage(CrashLane::Storage,"Read library index");
    const uint32_t start=millis();LibraryRefreshStats result{};
    auto* previous_mem=storage_allocate(sizeof(LibraryIndex));
    auto* previous=previous_mem?new(previous_mem) LibraryIndex{}:nullptr;
    result.cache_read=previous&&read_library_index(*previous);
    if(!result.cache_read&&previous){previous->count=0;previous->truncated=false;}
    out.count=0;out.truncated=false;out.fingerprint=0;
    auto* mem=storage_allocate(sizeof(ScopedCatalog));if(!mem){std::free(previous);return false;}auto* scan=new(mem) ScopedCatalog{};
    bool complete=true;
    // Each root has its own bounded discovery budget. No tile directories read.
    for(unsigned root_index=0;root_index<(selected_scope?1u:2u);++root_index){
        Scope scope;
        if(selected_scope)scope=*selected_scope;
        else {const char* root=root_index?legacy_map_root:map_data_root;if(!SD.exists(root))continue;std::snprintf(scope.primary,sizeof(scope.primary),"%s",root);}
        crash_stage(CrashLane::Storage,"Scan collection folders");
        if(!scan_scope(scope,*scan,false,keep_going))complete=false;
        out.truncated|=scan->truncated;
        for(unsigned i=0;i<scan->count;++i){
            if(keep_going&&!keep_going()){std::free(scan);std::free(previous);return false;}
            if(out.count==library_limit){out.truncated=true;break;}
            const auto& layer=scan->layers[i];auto& e=out.entries[out.count++];
            crash_stage(CrashLane::Storage,"Inspect collection file");uint32_t identity=0;bool ordinary=file_identity(layer.path,identity);
            const LibraryEntry* old=nullptr;
            if(previous&&result.cache_read){
                auto* end=previous->entries+previous->count;
                auto* it=std::lower_bound(previous->entries,end,layer.path,[](const LibraryEntry& a,const char* p){return std::strcmp(a.pack.path,p)<0;});
                if(it!=end&&!std::strcmp(it->pack.path,layer.path))old=it;
            }
            if(!force&&layer.issue==FileIssue::None&&ordinary&&old&&old->identity==identity&&old->kind==layer.kind&&old->status!=LibraryStatus::Unreadable&&old->parts<=1){
                e=*old;++result.reused;
            }else{inspect(layer,e);e.identity=ordinary?identity:0;++result.inspected;}
        }
    }
    std::free(scan);
    if(keep_going&&!keep_going()){std::free(previous);return false;}
    std::sort(out.entries,out.entries+out.count,[](const LibraryEntry& a,const LibraryEntry& b){return std::strcmp(a.pack.path,b.pack.path)<0;});
    out.fingerprint=library_fingerprint(out);
    if(previous&&result.cache_read){
        for(unsigned i=0;i<previous->count;++i){
            if(selected_scope){
                bool included=false;
                for(unsigned k=0;k<collection_count(*selected_scope);++k)
                    if(collection_path_covers(collection_path(*selected_scope,k),previous->entries[i].pack.path)){included=true;break;}
                if(!included)continue;
            }
            auto* end=out.entries+out.count;auto* found=std::lower_bound(out.entries,end,previous->entries[i].pack.path,[](const LibraryEntry& a,const char* p){return std::strcmp(a.pack.path,p)<0;});
            if(found==end||std::strcmp(found->pack.path,previous->entries[i].pack.path))++result.removed;
        }
    }
    // Skip writes for unchanged catalogs. A missing or damaged cache is rebuilt.
    crash_stage(CrashLane::Storage,"Persist library index");
    if(!selected_scope){
        if(force||!result.cache_read||previous->fingerprint!=out.fingerprint)
            result.cache_written=write_library_index(out);
    }else if(previous&&complete&&!out.truncated&&!previous->truncated&&
             (!result.cache_read||result.inspected||result.removed)){
        // A scoped refresh replaces only its own rows. Reuse previous PSRAM,
        // keeping the returned list scoped and unrelated collections intact.
        const uint32_t original=previous->fingerprint;
        unsigned kept=0;
        for(unsigned i=0;i<previous->count;++i){
            bool selected=false;
            for(unsigned j=0;j<collection_count(*selected_scope);++j)
                if(collection_path_covers(collection_path(*selected_scope,j),previous->entries[i].pack.path)){selected=true;break;}
            if(!selected)previous->entries[kept++]=previous->entries[i];
        }
        if(kept+out.count<=library_limit){
            previous->count=kept;
            for(unsigned i=0;i<out.count;++i)previous->entries[previous->count++]=out.entries[i];
            std::sort(previous->entries,previous->entries+previous->count,[](const LibraryEntry& a,const LibraryEntry& b){
                return std::strcmp(a.pack.path,b.pack.path)<0;
            });
            if((!result.cache_read||original!=library_fingerprint(*previous))&&(!keep_going||keep_going()))
                result.cache_written=write_library_index(*previous);
        }
    }
    std::free(previous);result.duration_ms=millis()-start;if(stats)*stats=result;return !selected_scope||complete;
}
}
