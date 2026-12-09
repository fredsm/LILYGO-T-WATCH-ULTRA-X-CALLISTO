#include "../../src/pmtiles_reader.h"
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps::pmtiles;
static void put64(uint8_t* p,uint64_t v){for(unsigned i=0;i<8;++i)p[i]=uint8_t(v>>(8*i));}
int main(){
    uint64_t id=0;
    CHECK(tile_id(0,0,0,id)&&id==0);
    CHECK(tile_id(1,0,0,id)&&id==1);CHECK(tile_id(1,0,1,id)&&id==2);
    CHECK(tile_id(1,1,1,id)&&id==3);CHECK(tile_id(1,1,0,id)&&id==4);
    CHECK(tile_id(12,3423,1763,id)&&id==19078479);
    CHECK(!tile_id(2,4,0,id)&&!tile_id(-1,0,0,id));
    uint8_t h[127]{};std::memcpy(h,"PMTiles",7);h[7]=3;
    put64(h+8,127);put64(h+16,9);put64(h+56,136);put64(h+64,100);
    h[97]=1;h[98]=1;h[99]=2;h[101]=18;
    Header header;CHECK(parse_header(h,sizeof(h),236,header));CHECK(header.tiles.offset==136&&header.max_zoom==18);
    CHECK(!parse_header(h,sizeof(h),235,header));h[7]=2;CHECK(!parse_header(h,sizeof(h),236,header));h[7]=3;
    put64(h+56,128);CHECK(!parse_header(h,sizeof(h),236,header));
    put64(h+56,0x100000000ULL);CHECK(parse_header(h,sizeof(h),0x100000064ULL,header));
    const uint8_t directory[]={2,5,5,3,0,4,6,1,0};
    Entry entries[2];size_t n=0;CHECK(decode_directory(directory,sizeof(directory),entries,2,n)&&n==2);
    CHECK(entries[0].id==5&&entries[0].run==3&&entries[0].offset==0);
    CHECK(entries[1].id==10&&entries[1].run==0&&entries[1].offset==4);
    CHECK(!find_entry(entries,n,4)&&find_entry(entries,n,7)==entries&&!find_entry(entries,n,8));
    CHECK(find_entry(entries,n,10)==entries+1);
    CHECK(!decode_directory(directory,sizeof(directory)-1,entries,2,n));
    const uint8_t bad[]={1,0,1,1,0};CHECK(!decode_directory(bad,sizeof(bad),entries,2,n));
    Range result;CHECK(within({100,20},5,15,result)&&result.offset==105);
    CHECK(!within({100,20},5,16,result));
    return 0;
}
