#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <algorithm>

// Canonical little-endian CALLISTO tracks v1/v2. No native struct padding or
// floating-point representation on disk. A point is exactly 16 bytes.
namespace track_format {
inline constexpr char magic[]="CTRK1\r\n",magic_v2[]="CTRK2\r\n";
constexpr unsigned legacy_version=1,pause_version=2;
constexpr uint32_t pause_tag=0x31535550u,pause_marker=0x80000000u; // PUS1, impossible latitude
inline constexpr char extension[]=".trk";
constexpr unsigned header_bytes=24,block_header_bytes=32,block_limit=64,file_point_limit=65536;
constexpr uint32_t min_utc=1577836800u,max_utc=4102444800u;
inline uint32_t get(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
inline void put(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(i*8));}
inline int32_t signed32(uint32_t v){return v<=INT32_MAX?int32_t(v):int32_t(int64_t(v)-4294967296LL);}
inline uint32_t crc(const void* data,size_t n,uint32_t c=0xffffffffu){auto* p=static_cast<const uint8_t*>(data);while(n--){c^=*p++;for(unsigned i=0;i<8;++i)c=(c>>1)^(0xedb88320u&uint32_t(-int32_t(c&1)));}return c;}
inline uint32_t digest(const void* data,size_t n,uint32_t h=2166136261u){auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
inline bool time_valid(uint32_t utc){return !utc||(utc>=min_utc&&utc<max_utc);}
struct Record {
    uint8_t bytes[16]{};
    int32_t lat()const{return signed32(get(bytes));}
    int32_t lon()const{return signed32(get(bytes+4));}
    uint32_t utc()const{return get(bytes+8);}
    uint32_t meta()const{return get(bytes+12);}
    int32_t altitude_cm()const{uint32_t v=meta()&0x1fffffff;return v&0x10000000?int32_t(int64_t(v)-0x20000000LL):int32_t(v);}
    bool split()const{return meta()&(1u<<29);}
    bool altitude_valid()const{return meta()&(1u<<30);}
    bool external()const{return meta()&(1u<<31);}
    bool pause()const{return get(bytes)==pause_marker;}
    uint32_t pause_start()const{return get(bytes+4);}
    uint32_t pause_end()const{return get(bytes+8);}
    bool valid_pause()const{return pause()&&meta()==pause_tag&&pause_start()&&time_valid(pause_start())&&time_valid(pause_end())&&pause_end()>pause_start();}
    bool valid()const{return lat()>=-900000000&&lat()<=900000000&&lon()>=-1800000000&&lon()<=1800000000&&time_valid(utc())&&
        (altitude_valid()?(altitude_cm()>=-10000000&&altitude_cm()<=10000000):altitude_cm()==0);}
};
static_assert(sizeof(Record)==16,"Track point wire size");
inline Record make(int32_t lat,int32_t lon,uint32_t utc,int32_t altitude_cm,bool alt,bool split,bool external){Record r;
    put(r.bytes,uint32_t(lat));put(r.bytes+4,uint32_t(lon));put(r.bytes+8,utc);
    put(r.bytes+12,(alt?uint32_t(altitude_cm)&0x1fffffffu:0u)|(uint32_t(split)<<29)|(uint32_t(alt)<<30)|(uint32_t(external)<<31));return r;
}
// A completed pause consumes exactly one wire entry, never a map point.
inline Record make_pause(uint32_t start,uint32_t end){Record r;put(r.bytes,pause_marker);put(r.bytes+4,start);put(r.bytes+8,end);put(r.bytes+12,pause_tag);return r;}
struct Header {uint32_t stamp=0,suffix=0,interval=5;unsigned version=legacy_version;};
inline bool valid(const Header& h){return (h.version==legacy_version||h.version==pause_version)&&time_valid(h.stamp)&&h.suffix<1000&&(h.interval==1||h.interval==5||h.interval==15||h.interval==30);}
inline void encode(const Header& h,uint8_t (&b)[header_bytes]){memcpy(b,h.version==pause_version?magic_v2:magic,sizeof(magic));put(b+8,h.stamp);put(b+12,h.suffix);put(b+16,h.interval);put(b+20,~crc(b,20));}
inline bool decode(const uint8_t (&b)[header_bytes],Header& h){const unsigned version=!memcmp(b,magic,sizeof(magic))?legacy_version:!memcmp(b,magic_v2,sizeof(magic))?pause_version:0;if(!version||get(b+20)!=~crc(b,20))return false;h={get(b+8),get(b+12),get(b+16),version};return valid(h);}
// Each block contains its sequence (first ordinal), count, bounding box and
// CRC over the complete header and payload. The preceding block's endpoint
// is considered externally when testing inter-block segment visibility.
struct Block {
    uint8_t header[block_header_bytes]{};Record records[block_limit];
    unsigned first()const{return get(header+4);}
    unsigned count()const{return get(header+8);}
    int32_t min_lat()const{return signed32(get(header+12));}int32_t max_lat()const{return signed32(get(header+16));}
    int32_t min_lon()const{return signed32(get(header+20));}int32_t max_lon()const{return signed32(get(header+24));}
    size_t size()const{return block_header_bytes+size_t(count())*sizeof(Record);}
};
inline bool block_header_valid(const Block& b,unsigned expected){return !memcmp(b.header,"BLK1",4)&&b.first()==expected&&b.count()&&b.count()<=block_limit&&expected<=file_point_limit-b.count();}
// First/count and checksums cover ALL entries (points and metadata), preserving
// exact prefix/ambiguous-write recovery. Bounds cover only actual GPS points.
inline bool bounds(const Record* p,unsigned n,int32_t (&out)[4],unsigned version=legacy_version){
    if(!n||n>block_limit||(version!=legacy_version&&version!=pause_version))return false;bool have=false;for(auto& v:out)v=0;
    for(unsigned i=0;i<n;++i){
        if(p[i].pause()){if(version!=pause_version||!p[i].valid_pause())return false;continue;}
        if(!p[i].valid())return false;
        if(!have){out[0]=out[1]=p[i].lat();out[2]=out[3]=p[i].lon();have=true;}
        else{out[0]=std::min(out[0],p[i].lat());out[1]=std::max(out[1],p[i].lat());out[2]=std::min(out[2],p[i].lon());out[3]=std::max(out[3],p[i].lon());}
    }return true;
}
inline bool prepare(Block& b,unsigned first,const Record* records,unsigned n,unsigned version=legacy_version){int32_t box[4];if(!bounds(records,n,box,version)||first>file_point_limit-n)return false;memcpy(b.header,"BLK1",4);put(b.header+4,first);put(b.header+8,n);for(unsigned i=0;i<4;++i)put(b.header+12+i*4,uint32_t(box[i]));memcpy(b.records,records,n*sizeof(Record));put(b.header+28,~crc(b.records,n*sizeof(Record),crc(b.header,28)));return true;}
inline bool validate(const Block& b,unsigned expected,unsigned version=legacy_version){if(!block_header_valid(b,expected)||get(b.header+28)!=~crc(b.records,b.count()*sizeof(Record),crc(b.header,28)))return false;int32_t box[4];if(!bounds(b.records,b.count(),box,version))return false;for(unsigned i=0;i<4;++i)if(get(b.header+12+i*4)!=uint32_t(box[i]))return false;return true;}
inline bool native_name(const char* name){size_t n=name?strlen(name):0;return n>4&&!strcmp(name+n-4,extension);}
}
