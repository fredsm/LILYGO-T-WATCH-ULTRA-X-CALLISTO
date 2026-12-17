#include "pmtiles_reader.h"
#include <cstring>
namespace maps { namespace pmtiles {
namespace {
uint64_t le64(const uint8_t* p){uint64_t v=0;for(unsigned i=0;i<8;++i)v|=uint64_t(p[i])<<(8*i);return v;}
int64_t signed32(const uint8_t* p){uint64_t v=0;for(unsigned i=0;i<4;++i)v|=uint64_t(p[i])<<(8*i);return v>=0x80000000ULL?int64_t(v)-0x100000000LL:int64_t(v);}
bool range_ok(Range r,uint64_t size){return r.offset<=size&&r.length<=size-r.offset&&(!r.length||r.offset>=header_bytes);}
bool varint(const uint8_t*& p,const uint8_t* end,uint64_t& v){
    v=0;for(unsigned shift=0;shift<=63;shift+=7){
        if(p==end)return false;const uint8_t b=*p++;
        if(shift==63&&(b&0xfe))return false;
        v|=uint64_t(b&127)<<shift;if(!(b&128))return true;
    }return false;
}
}
bool parse_header(const uint8_t* p,size_t n,uint64_t size,Header& out){
    out=Header{};if(!p||n<header_bytes||size<header_bytes||std::memcmp(p,"PMTiles",7)||p[7]!=3)return false;
    Header h;h.root={le64(p+8),le64(p+16)};h.metadata={le64(p+24),le64(p+32)};
    h.leaves={le64(p+40),le64(p+48)};h.tiles={le64(p+56),le64(p+64)};
    if(!range_ok(h.root,size)||!range_ok(h.metadata,size)||!range_ok(h.leaves,size)||!range_ok(h.tiles,size)||
       !h.root.length||h.root.offset>16384||h.root.length>16384-h.root.offset)return false;
    const Range ranges[]={h.root,h.metadata,h.leaves,h.tiles};
    for(unsigned i=0;i<4;++i)for(unsigned j=i+1;j<4;++j)
        if(ranges[i].length&&ranges[j].length&&ranges[i].offset<ranges[j].offset+ranges[j].length&&ranges[j].offset<ranges[i].offset+ranges[i].length)return false;
    h.internal_compression=p[97];h.tile_compression=p[98];h.tile_type=p[99];
    h.min_zoom=p[100];h.max_zoom=p[101];h.center_zoom=p[118];
    h.west=signed32(p+102)/1e7;h.south=signed32(p+106)/1e7;
    h.east=signed32(p+110)/1e7;h.north=signed32(p+114)/1e7;
    h.has_bounds=h.west>=-180&&h.west<=180&&h.east>=-180&&h.east<=180&&h.south>=-90&&h.north<=90&&h.south<h.north&&h.west!=h.east;
    h.center_lon=signed32(p+119)/1e7;h.center_lat=signed32(p+123)/1e7;
    if(h.min_zoom>h.max_zoom||h.max_zoom>31)return false;
    out=h;return true;
}
bool tile_id(int z,int x,int y,uint64_t& out){
    if(z<0||z>31||x<0||y<0)return false;
    const uint64_t n=1ULL<<z;if(uint64_t(x)>=n||uint64_t(y)>=n)return false;
    // Hilbert orientation uses the low bits of the coordinates after rotation.
    uint64_t xx=uint64_t(x),yy=uint64_t(y),d=0;
    for(uint64_t s=n/2;s;s/=2){
        const uint64_t rx=(xx&s)!=0,ry=(yy&s)!=0;
        d+=s*s*((3*rx)^ry);
        if(!ry){if(rx){xx=(n-1)-xx;yy=(n-1)-yy;}const uint64_t t=xx;xx=yy;yy=t;}
    }
    out=((1ULL<<(2*z))-1)/3+d;return true;
}
bool tile_coordinates(uint64_t id,int& z,int& x,int& y){
    if(id>=UINT64_MAX/3)return false;
    z=0;while(z<31&&id>=((1ULL<<(2*(z+1)))-1)/3)++z;
    uint64_t d=id-((1ULL<<(2*z))-1)/3,xx=0,yy=0;
    for(uint64_t s=1;s<(1ULL<<z);s*=2){unsigned rx=(d/2)&1,ry=(d^rx)&1;if(!ry){if(rx){xx=s-1-xx;yy=s-1-yy;}auto t=xx;xx=yy;yy=t;}xx+=s*rx;yy+=s*ry;d/=4;}
    x=int(xx);y=int(yy);return true;
}
bool directory_count(const uint8_t* data,size_t n,size_t& count){
    count=0;if(!data||!n||n>max_directory_bytes)return false;
    const uint8_t* p=data;uint64_t num=0;
    if(!varint(p,data+n,num)||!num||num>max_entries||num>(n-1)/4)return false;
    count=size_t(num);return true;
}
bool decode_directory(const uint8_t* data,size_t n,Entry* entries,size_t capacity,size_t& count){
    count=0;if(!data||!entries||!n||n>max_directory_bytes)return false;
    const uint8_t* p=data;const uint8_t* end=data+n;uint64_t num=0,v=0;
    if(!varint(p,end,num)||!num||num>capacity||num>max_entries||num>(n-1)/4)return false;
    uint64_t id=0;
    for(size_t i=0;i<num;++i){
        if(!varint(p,end,v)||(i&&v==0)||v>UINT64_MAX-id)return false;
        id+=v;entries[i]=Entry{};entries[i].id=id;
    }
    for(size_t i=0;i<num;++i){
        if(!varint(p,end,v)||(v&&v-1>UINT64_MAX-entries[i].id))return false;
        if(i+1<num&&v>entries[i+1].id-entries[i].id)return false;
        entries[i].run=v;
    }
    for(size_t i=0;i<num;++i){if(!varint(p,end,v)||!v)return false;entries[i].length=v;}
    for(size_t i=0;i<num;++i){
        if(!varint(p,end,v)||(!i&&!v))return false;
        if(v)entries[i].offset=v-1;
        else entries[i].offset=entries[i-1].offset+entries[i-1].length;
        if(entries[i].length>UINT64_MAX-entries[i].offset)return false;
    }
    if(p!=end)return false;count=size_t(num);return true;
}
const Entry* find_entry(const Entry* e,size_t n,uint64_t id){
    size_t lo=0,hi=n;while(lo<hi){size_t mid=lo+(hi-lo)/2;if(e[mid].id<=id)lo=mid+1;else hi=mid;}
    if(!lo)return nullptr;const Entry& v=e[lo-1];return !v.run||id-v.id<v.run?&v:nullptr;
}
bool within(Range range,uint64_t offset,uint64_t length,Range& out){
    if(offset>range.length||length>range.length-offset||offset>UINT64_MAX-range.offset||length>UINT64_MAX-(range.offset+offset))return false;
    out={range.offset+offset,length};return true;
}
}}
