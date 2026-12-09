#include "map_png_decoder.h"
#include <cstdlib>
#include <cstring>
#include <cstddef>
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
uint32_t crc32(const uint8_t* p,size_t n){
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<n;++i){crc^=p[i];for(int b=0;b<8;++b)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1u)));}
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
TileStatus decode_png(const uint8_t* data,size_t size,uint16_t*& pixels){
    pixels=nullptr;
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
        const unsigned r=rgba[4*i]*a/255,g=rgba[4*i+1]*a/255,b=rgba[4*i+2]*a/255;
        out[i]=uint16_t((r>>3)<<11|(g>>2)<<5|(b>>3));
    }
    stbi_image_free(rgba);pixels=out;return TileStatus::Ready;
}
}
