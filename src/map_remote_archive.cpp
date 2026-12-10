#include "map_remote_archive.h"
#include "pmtiles_reader.h"
#include "map_png_decoder.h"
#include "storage_manager.h"
#include <cstring>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
bool number(const char*& p,uint64_t& v){v=0;if(*p<'0'||*p>'9')return false;while(*p>='0'&&*p<='9'){unsigned d=*p++-'0';if(v>(UINT64_MAX-d)/10)return false;v=v*10+d;}return true;}
}
bool parse_map_content_range(const char* p,uint64_t offset,uint64_t length,uint64_t& total){
    if(!p||!length||offset>UINT64_MAX-(length-1)||std::strncmp(p,"bytes ",6))return false;p+=6;
    uint64_t first,last,size;if(!number(p,first)||*p++!='-'||!number(p,last)||*p++!='/'||!number(p,size)||*p)return false;
    if(first!=offset||last!=offset+length-1||last>=size)return false;total=size;return true;
}
TileStatus remote_archive_tile(RemoteRead read,void* ctx,TileKey key,uint8_t*& data,size_t& bytes,TileEncoding& encoding){
    using namespace pmtiles;data=nullptr;bytes=0;uint64_t id=0,total=0;uint8_t* raw=nullptr;
    if(!read||!tile_id(key.z,key.x,key.y,id))return TileStatus::Invalid;
    auto status=read(ctx,0,header_bytes,raw,total);if(status!=TileStatus::Ready){std::free(raw);return status;}
    Header h;bool ok=raw&&parse_header(raw,header_bytes,total,h);std::free(raw);if(!ok)return TileStatus::Invalid;
    if((h.tile_type!=1&&h.tile_type!=2)||(h.internal_compression!=1&&h.internal_compression!=2)||(h.tile_compression!=1&&h.tile_compression!=2))return TileStatus::Invalid;
    if(key.z<h.min_zoom||key.z>h.max_zoom)return TileStatus::Missing;
    auto section=[&](Range range,uint8_t compression,size_t limit,uint8_t*& out,size_t& n){
        out=nullptr;n=0;if(!range.length||range.length>limit||range.offset>total||range.length>total-range.offset)return TileStatus::Invalid;
        uint64_t actual=0;auto st=read(ctx,range.offset,size_t(range.length),out,actual);
        if(st!=TileStatus::Ready||actual!=total){std::free(out);out=nullptr;return st==TileStatus::Ready?TileStatus::Invalid:st;}
        n=range.length;if(compression==1)return st;
        uint8_t* inflated=nullptr;size_t len=0;st=inflate_gzip(out,n,limit,inflated,len);std::free(out);out=inflated;n=len;return st;
    };
    Range dir=h.root;
    for(unsigned depth=0;depth<4;++depth){
        uint8_t* buf=nullptr;size_t n=0;status=section(dir,h.internal_compression,max_directory_bytes,buf,n);if(status!=TileStatus::Ready)return status;
        size_t capacity=0;if(!directory_count(buf,n,capacity)){std::free(buf);return TileStatus::Invalid;}
        auto* entries=static_cast<Entry*>(storage_allocate(capacity*sizeof(Entry)<1024?1024:capacity*sizeof(Entry)));
        if(!entries){std::free(buf);return TileStatus::Retry;}
        for(size_t i=0;i<capacity;++i)new(entries+i) Entry{};
        size_t count=0;ok=decode_directory(buf,n,entries,capacity,count);std::free(buf);
        Entry e{};const Entry* match=ok?find_entry(entries,count,id):nullptr;if(match)e=*match;bool found=match!=nullptr;std::free(entries);
        if(!ok)return TileStatus::Invalid;if(!found)return TileStatus::Missing;
        Range next;if(!within(e.run?h.tiles:h.leaves,e.offset,e.length,next))return TileStatus::Invalid;
        if(e.run){encoding=h.tile_type==1?TileEncoding::MVT:TileEncoding::PNG;return section(next,h.tile_compression,max_png_bytes,data,bytes);}
        if(next.offset==dir.offset&&next.length==dir.length)return TileStatus::Invalid;dir=next;
    }return TileStatus::Invalid;
}
}
