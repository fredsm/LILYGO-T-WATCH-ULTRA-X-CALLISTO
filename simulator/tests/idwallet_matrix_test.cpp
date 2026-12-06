#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/idwallet_matrix.h"
#include <cassert>
#include <iostream>

using namespace idwallet;
static uint32_t digest(const MatrixSymbol& m){
    uint32_t h=2166136261u;
    for(unsigned y=0;y<m.size;++y)for(unsigned x=0;x<m.size;++x){h^=m.dark(x,y);h*=16777619u;}
    return h;
}
static void check(const std::string& text,unsigned az_size,uint32_t az_hash,unsigned dm_size,uint32_t dm_hash){
    MatrixSymbol m;
    assert(aztec_encode(text,"UTF-8",m));assert(m.size==az_size&&digest(m)==az_hash);
    // The compact/full finder pattern must be centered.
    unsigned c=m.size/2;assert(m.dark(c,c)&&!m.dark(c-1,c)&&m.dark(c-2,c));
    assert(datamatrix_encode(text,"UTF-8",m));assert(m.size==dm_size&&digest(m)==dm_hash);
    for(unsigned x=0;x<m.size;++x){assert(m.dark(0,x)&&m.dark(x,m.size-1));}
    m.clear();assert(m.size==0&&m.pixels.empty()&&m.pixels.capacity()==0);
}
int main(){
    // Golden matrices were independently round-trip decoded by ZXing-C++.
    check("A",15,0x75271f3e,10,0xb6f3f6d5);
    check("ABC123",15,0x9301b1b8,12,0x957b1a30);
    check("Hello, world!\r\n",19,0x04511abe,18,0x7e4b2b4d);
    check("UTF-8 sample \xc3\xa9 \xe2\x82\xac",23,0x476c2b14,22,0xead30bfe);
    MatrixSymbol m;
    // Exercise all square ECC200 sizes and Aztec compact/full layers.
    for(unsigned n:{3u,5u,8u,12u,18u,22u,30u,36u,44u,62u,86u,114u,144u,174u,204u,280u,368u,456u,576u,696u,816u,1050u,1304u,1555u}){
        std::string text;for(unsigned i=0;i<n;++i)text+=char('A'+i%26);
        assert(aztec_encode(text,"UTF-8",m)&&m.size<=151);
        assert(datamatrix_encode(text,"UTF-8",m)&&m.size<=144);
    }
    assert(aztec_encode("caf\xc3\xa9","ISO-8859-1",m));
    assert(datamatrix_encode("caf\xc3\xa9","ISO-8859-1",m));
    assert(!aztec_encode("\xc3\xa9","US-ASCII",m)&&m.pixels.empty());
    assert(!datamatrix_encode("\xc0\x80","UTF-8",m)&&m.pixels.empty());
    assert(!datamatrix_encode(std::string(2048,'A'),"UTF-8",m)&&m.pixels.empty());
    assert(datamatrix_encode(std::string(2048,'1'),"UTF-8",m)); // two-digit compaction
    assert(!aztec_encode(std::string(2048,'\x01'),"UTF-8",m)&&m.pixels.empty());
    std::cout<<"Aztec/Data Matrix vectors, bounds, ECC regions and cleanup passed\n";
}
