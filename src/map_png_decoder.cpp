#include "map_png_decoder.h"
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include <atomic>
#include "storage_manager.h"
#ifndef TWATCH_SIMULATOR
#include <esp_heap_caps.h>
#endif
namespace {
// Only one decoder job is admitted at a time. Bound all temporary allocations,
// including realloc's transient second buffer, to a 2 MiB PSRAM arena budget.
constexpr size_t scratch_limit=2*1024*1024;
union Allocation { size_t size; std::max_align_t align; };
size_t scratch_used=0;
bool allocation_failed=false;
std::atomic_flag decoder_busy=ATOMIC_FLAG_INIT;
struct DecoderLease{bool held=!decoder_busy.test_and_set(std::memory_order_acquire);~DecoderLease(){if(held)decoder_busy.clear(std::memory_order_release);}};
void* png_alloc(size_t n){
    if(n>scratch_limit-sizeof(Allocation)||n+sizeof(Allocation)>scratch_limit-scratch_used){allocation_failed=true;return nullptr;}
    const size_t total=n+sizeof(Allocation);
#ifdef TWATCH_SIMULATOR
    auto* p=static_cast<Allocation*>(std::malloc(total));
#else
    auto* p=static_cast<Allocation*>(heap_caps_malloc(total,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
    if(!p){allocation_failed=true;return nullptr;}
    p->size=total;scratch_used+=total;return p+1;
}
void png_free(void* p){
    if(!p)return;auto* h=static_cast<Allocation*>(p)-1;scratch_used-=h->size;std::free(h);
}
void* png_realloc(void* p,size_t n){
    if(!p)return png_alloc(n);
    if(!n){png_free(p);return nullptr;}
    const size_t old=(static_cast<Allocation*>(p)-1)->size-sizeof(Allocation);
    if(n<=old)return p;
    auto* q=png_alloc(n);if(!q)return nullptr;
    std::memcpy(q,p,old);png_free(p);return q;
}
uint32_t be32(const uint8_t* p){return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|p[3];}
// Four-bit CRC table: two lookups per byte instead of eight bit steps.
constexpr uint32_t crc_nibble[16]={0x00000000u,0x1db71064u,0x3b6e20c8u,0x26d930acu,0x76dc4190u,0x6b6b51f4u,0x4db26158u,0x5005713cu,0xedb88320u,0xf00f9344u,0xd6d6a3e8u,0xcb61b38cu,0x9b64c2b0u,0x86d3d2d4u,0xa00ae278u,0xbdbdf21cu};
uint32_t crc32(const uint8_t* p,size_t n){
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<n;++i){crc^=p[i];crc=(crc>>4)^crc_nibble[crc&15];crc=(crc>>4)^crc_nibble[crc&15];}
    return ~crc;
}
// stb_image deliberately does not check PNG CRCs; validate all chunks first.
// Reject oversized images before any decoder allocation.
bool valid_png(const uint8_t* p,size_t n){
    static const uint8_t sig[]={137,80,78,71,13,10,26,10};
    if(!p||n<45||n>maps::max_png_bytes||std::memcmp(p,sig,8))return false;
    if(be32(p+8)!=13||std::memcmp(p+12,"IHDR",4)||be32(p+16)!=256||be32(p+20)!=256)return false;
    bool idat=false;size_t off=8;
    while(n-off>=12){
        const size_t len=be32(p+off);
        if(len>n-off-12)return false;
        const auto* type=p+off+4;
        if(crc32(type,len+4)!=be32(type+4+len))return false;
        if(!std::memcmp(type,"IDAT",4))idat=true;
        if(!std::memcmp(type,"IEND",4))return idat&&len==0&&off+12==n;
        off+=len+12;
    }
    return false;
}
}
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_MAX_DIMENSIONS 256
#define STBI_MALLOC(sz) png_alloc(sz)
#define STBI_REALLOC(p,sz) png_realloc(p,sz)
#define STBI_FREE(p) png_free(p)
#include "third_party/stb_image.h"

namespace maps {
TileStatus inflate_gzip(const uint8_t* data,size_t size,size_t limit,uint8_t*& out,size_t& bytes,bool allow_empty){
    out=nullptr;bytes=0;
    DecoderLease lease;if(!lease.held)return TileStatus::Retry;
    if(!data||size<18||size>max_png_bytes||limit>max_png_bytes||
       data[0]!=0x1f||data[1]!=0x8b||data[2]!=8||(data[3]&0xe0))return TileStatus::Invalid;
    const size_t end=size-8;size_t pos=10;const unsigned flags=data[3];
    auto le32=[](const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);};
    if(flags&4){
        if(end-pos<2)return TileStatus::Invalid;
        size_t n=unsigned(data[pos])|(unsigned(data[pos+1])<<8);pos+=2;
        if(n>end-pos)return TileStatus::Invalid;pos+=n;
    }
    for(unsigned flag=8;flag<=16;flag*=2)if(flags&flag){
        while(pos<end&&data[pos])++pos;if(pos==end)return TileStatus::Invalid;++pos;
    }
    if(flags&2){
        if(end-pos<2)return TileStatus::Invalid;
        const uint32_t expected=unsigned(data[pos])|(unsigned(data[pos+1])<<8);
        if((crc32(data,pos)&0xffffu)!=expected)return TileStatus::Invalid;pos+=2;
    }
    const size_t expected=le32(data+end+4);
    if(pos>=end||(!expected&&!allow_empty)||expected>limit)return TileStatus::Invalid;
    auto* buffer=static_cast<uint8_t*>(storage_allocate(expected?expected:1));
    if(!buffer)return TileStatus::Retry;
    // Use the same bounded PSRAM allocator as PNG, including Huffman state.
    allocation_failed=false;
    auto* state=static_cast<stbi__zbuf*>(png_alloc(sizeof(stbi__zbuf)));
    if(!state){std::free(buffer);return TileStatus::Retry;}
    state->zbuffer=const_cast<uint8_t*>(data+pos);state->zbuffer_end=const_cast<uint8_t*>(data+end);
    const bool ok=stbi__do_zlib(state,reinterpret_cast<char*>(buffer),int(expected?expected:1),0,0)!=0;
    const bool exact=ok&&size_t(state->zout-state->zout_start)==expected;
    png_free(state);
    if(!exact||crc32(buffer,expected)!=le32(data+end)){std::free(buffer);return allocation_failed?TileStatus::Retry:TileStatus::Invalid;}
    out=buffer;bytes=expected;return TileStatus::Ready;
}
uint16_t blend_png_pixel(uint16_t base,uint8_t r,uint8_t g,uint8_t b,uint8_t alpha,uint8_t opacity){
    unsigned a=(unsigned(alpha)*unsigned(opacity>100?100:opacity)+50)/100;
    if(!a)return base;
    if(a==255)return uint16_t((r>>3)<<11|(g>>2)<<5|(b>>3));
    unsigned br=(base>>11)&31,bg=(base>>5)&63,bb=base&31;
    br=(br<<3)|(br>>2);bg=(bg<<2)|(bg>>4);bb=(bb<<3)|(bb>>2);
    unsigned rr=(unsigned(r)*a+br*(255-a)+127)/255;
    unsigned gg=(unsigned(g)*a+bg*(255-a)+127)/255;
    unsigned bl=(unsigned(b)*a+bb*(255-a)+127)/255;
    return uint16_t((rr>>3)<<11|(gg>>2)<<5|(bl>>3));
}
TileStatus composite_png(const uint8_t* data,size_t size,uint16_t* base,uint8_t opacity){
    if(!base||opacity>100)return TileStatus::Invalid;
    if(!opacity)return TileStatus::Ready;
    DecoderLease lease;if(!lease.held)return TileStatus::Retry;
    if(!valid_png(data,size))return TileStatus::Invalid;
    allocation_failed=false;int w=0,h=0,channels=0;
    auto* rgba=stbi_load_from_memory(data,int(size),&w,&h,&channels,4);
    if(!rgba)return allocation_failed?TileStatus::Retry:TileStatus::Invalid;
    if(w!=256||h!=256){stbi_image_free(rgba);return TileStatus::Invalid;}
    // Entire PNG is validated and decoded before touching destination.
    for(size_t i=0;i<tile_pixels;++i)base[i]=blend_png_pixel(base[i],rgba[4*i],rgba[4*i+1],rgba[4*i+2],rgba[4*i+3],opacity);
    stbi_image_free(rgba);return TileStatus::Ready;
}
TileStatus decode_png(const uint8_t* data,size_t size,uint16_t*& pixels){
    pixels=nullptr;
    DecoderLease lease;if(!lease.held)return TileStatus::Retry;
    if(!valid_png(data,size))return TileStatus::Invalid;
    allocation_failed=false;
    int w=0,h=0,channels=0;
    auto* rgba=stbi_load_from_memory(data,int(size),&w,&h,&channels,4);
    if(!rgba)return allocation_failed?TileStatus::Retry:TileStatus::Invalid;
    if(w!=256||h!=256){stbi_image_free(rgba);return TileStatus::Invalid;}
#ifdef TWATCH_SIMULATOR
    auto* out=static_cast<uint16_t*>(std::malloc(tile_bytes));
#else
    auto* out=static_cast<uint16_t*>(heap_caps_malloc(tile_bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
    if(!out){stbi_image_free(rgba);return TileStatus::Retry;}
    for(size_t i=0;i<tile_pixels;++i){
        const unsigned a=rgba[4*i+3];
        if(!a){out[i]=0;continue;}
        if(a==255){out[i]=uint16_t((rgba[4*i]>>3)<<11|(rgba[4*i+1]>>2)<<5|(rgba[4*i+2]>>3));continue;}
        const unsigned r=rgba[4*i]*a/255,g=rgba[4*i+1]*a/255,b=rgba[4*i+2]*a/255;
        out[i]=uint16_t((r>>3)<<11|(g>>2)<<5|(b>>3));
    }
    stbi_image_free(rgba);pixels=out;return TileStatus::Ready;
}
}
