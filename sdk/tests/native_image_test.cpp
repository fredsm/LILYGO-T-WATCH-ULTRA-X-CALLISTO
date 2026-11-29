#ifdef NDEBUG
#undef NDEBUG
#endif
#include "image.h"
#include <cassert>
#include <vector>
#include <cstring>
#include <cstdio>
using namespace twatch::addons::native;
using Bytes=std::vector<uint8_t>;
namespace {
void u16(Bytes& b,size_t i,uint16_t v){b[i]=v;b[i+1]=v>>8;}
void u32(Bytes& b,size_t i,uint32_t v){for(unsigned j=0;j<4;++j)b[i+j]=uint8_t(v>>(j*8));}
constexpr uint32_t shoff=256;
void section(Bytes& b,unsigned i,uint32_t name,uint32_t type,uint32_t flags,uint32_t addr,uint32_t off,uint32_t size,uint32_t link=0,uint32_t entsize=0){
    auto p=shoff+i*40;u32(b,p,name);u32(b,p+4,type);u32(b,p+8,flags);u32(b,p+12,addr);u32(b,p+16,off);
    u32(b,p+20,size);u32(b,p+24,link);u32(b,p+32,4);u32(b,p+36,entsize);
}
Bytes fixture(){
    Bytes b(shoff+7*40);
    std::memcpy(b.data(),"\x7f""ELF",4);b[4]=1;b[5]=1;b[6]=1;
    u16(b,16,3);u16(b,18,94);u32(b,20,1);u32(b,24,0x1000);u32(b,28,52);u32(b,32,shoff);
    u16(b,40,52);u16(b,42,32);u16(b,44,1);u16(b,46,40);u16(b,48,7);u16(b,50,6);
    u32(b,52,1);u32(b,56,84);u32(b,60,0x1000);u32(b,68,8);u32(b,72,8);u32(b,76,5);u32(b,80,4);
    // text, data (relative relocation word), dynamic symbols, strings, RELA, shstr.
    u32(b,92,0x1000);u32(b,132,1);u32(b,136,0x1000);b[144]=0x12;u16(b,146,1);
    b[148]=0;b[149]='f';b[150]=0;
    u32(b,152,0x1010);u32(b,156,5);u32(b,160,0);
    const char names[]="\0.text\0.data\0.dynsym\0.dynstr\0.rela.dyn\0.shstrtab\0";
    memcpy(b.data()+168,names,sizeof(names));
    section(b,1,1,1,6,0x1000,84,8);
    section(b,2,7,1,3,0x1010,92,4);
    section(b,3,13,11,2,0,116,32,4,16);
    section(b,4,21,3,2,0,148,3);
    section(b,5,29,4,2,0,152,12,3,12);
    section(b,6,39,3,0,0,168,sizeof(names));
    return b;
}
ImageResult validate(Bytes& b,size_t budget=256*1024){ImageInfo info{};return twatch::addons::native::validate(b.data(),b.size(),budget,info);}
}
int main(){
    auto good=fixture();ImageInfo info{};
    assert(twatch::addons::native::validate(good.data(),good.size(),256*1024,info)==ImageResult::Ok);
    assert(info.entry==0x1000&&info.loaded_bytes==12&&info.relocations==1);
    for(size_t n=0;n<good.size();++n)assert(twatch::addons::native::validate(good.data(),n,256*1024,info)!=ImageResult::Ok);
    auto b=good;b[5]=2;assert(validate(b)==ImageResult::Target);
    b=good;u16(b,18,62);assert(validate(b)==ImageResult::Target);
    b=good;u32(b,32,0xfffffff0);assert(validate(b)==ImageResult::Bounds);
    b=good;u32(b,shoff+40+16,0xffffffff);assert(validate(b)==ImageResult::Bounds);
    b=good;u32(b,shoff+80+12,0x1004);assert(validate(b)==ImageResult::Section);
    b=good;u32(b,shoff+80+4,14);assert(validate(b)==ImageResult::Section);
    b=good;u16(b,146,0);assert(validate(b)==ImageResult::Import);
    b=good;u32(b,156,1);assert(validate(b)==ImageResult::Relocation);
    b=good;u32(b,156,0x105);assert(validate(b)==ImageResult::Relocation);
    b=good;u32(b,152,0x1014);assert(validate(b)==ImageResult::Relocation);
    b=good;u32(b,92,0xdeadbeef);assert(validate(b)==ImageResult::Relocation);
    b=good;assert(validate(b,8)==ImageResult::Limit);
    b=good;u32(b,156,0x103);assert(validate(b)==ImageResult::Ok); // defined GLOB_DAT
    b=good;u32(b,156,0x103);u32(b,160,0xffffffff);assert(validate(b)==ImageResult::Relocation);
    // Real Xtensa IDF 4.4 layout: a single ignored GOT word points to
    // a stripped dynamic segment with zero file and memory size.
    auto got=good;
    constexpr uint32_t ph2=shoff+8*40;
    got.resize(ph2+64);
    std::memcpy(got.data()+ph2,got.data()+52,32);
    u32(got,28,ph2);u16(got,44,2);u16(got,48,8);
    u32(got,ph2+32,2);u32(got,ph2+40,0x1018);u32(got,ph2+60,4);
    const char got_names[]="\0.text\0.data\0.dynsym\0.dynstr\0.rela.dyn\0.shstrtab\0.got\0";
    std::memcpy(got.data()+168,got_names,sizeof(got_names));
    u32(got,shoff+6*40+20,sizeof(got_names));
    section(got,7,49,1,3,0x1020,96,4);
    u32(got,96,0x1018);
    assert(validate(got)==ImageResult::Ok);
    b=got;u32(b,96,0x1019);assert(validate(b)==ImageResult::Section);
    b=got;u32(b,shoff+7*40+20,8);assert(validate(b)==ImageResult::Section);
    b=got;u32(b,shoff+7*40+12,0x1010);assert(validate(b)==ImageResult::Section);
    b=got;u32(b,ph2+32,0);assert(validate(b)==ImageResult::Section);
    b=got;u32(b,ph2+52,4);assert(validate(b)==ImageResult::Import);
    b=got;u32(b,152,0x1020);assert(validate(b)==ImageResult::Relocation);
    b=got;u32(b,92,0x1020);assert(validate(b)==ImageResult::Relocation);
    // Fixed-seed single/multi-byte mutations exercise parser bounds under sanitizers.
    uint32_t seed=0xabbafeed;
    for(unsigned i=0;i<10000;++i){b=good;for(unsigned j=0;j<3;++j){seed=seed*1664525u+1013904223u;b[seed%b.size()]^=uint8_t(seed>>24);}validate(b);}
    puts("Native Xtensa ELF strict preflight, malformed image and relocation tests passed");
}
