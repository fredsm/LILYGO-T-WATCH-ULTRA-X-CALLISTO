#include "map_search_index.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <new>
namespace maps {
namespace {
uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
int32_t i32(const uint8_t* p){uint32_t n=u32(p);int32_t out;std::memcpy(&out,&n,4);return out;}
uint32_t hash(uint32_t h,const uint8_t* p,size_t n){while(n--)h=(h^*p++)*16777619u;return h;}
unsigned char lower(unsigned char c){return c>='A'&&c<='Z'?c+32:c;}
bool match(const char* t,const char* q,bool exact=false){if(!*q)return false;for(auto p=t;*p;++p){auto a=p,b=q;while(*a&&*b&&lower(*a)==lower(*b)){++a;++b;}if(!*b&&(!exact||(!*a&&p==t)))return true;if(exact)break;}return false;}
bool valid_text(const char* p,size_t n,bool required=false){auto* e=static_cast<const char*>(std::memchr(p,0,n));if(!e||(required&&p==e))return false;for(;p<e;++p)if(static_cast<unsigned char>(*p)<32||*p==127)return false;return true;}
bool decode(const uint8_t* p,SearchHit& h){
    int32_t lat=i32(p),lon=i32(p+4);if(lat<-900000000||lat>900000000||lon<-1800000000||lon>1800000000||p[8]>4||p[9]||p[10]||p[11])return false;
    auto name=reinterpret_cast<const char*>(p+12),address=reinterpret_cast<const char*>(p+76),category=reinterpret_cast<const char*>(p+204);
    if(!valid_text(name,64,true)||!valid_text(address,128)||!valid_text(category,32))return false;
    for(unsigned i=236;i<256;++i)if(p[i])return false;
    h=SearchHit{};h.location.point={lat,lon,false};h.location.source=LocationSource::Map;h.kind=SearchKind(p[8]);
    std::memcpy(h.location.name,name,64);std::memcpy(h.address,address,128);std::memcpy(h.category,category,32);return true;
}
unsigned score(const SearchHit& h,const char* q){
    if(match(h.location.name,q,true))return 100;if(match(h.address,q,true))return 95;
    if(match(h.location.name,q))return 80;if(match(h.address,q))return 65;if(match(h.category,q))return 40;
    return 0;
}
}
bool valid_search_index_path(const char* path){
    if(!path)return false;constexpr char prefix[]="/maps/index/search/";size_t n=std::strlen(path);
    if(n<=sizeof(prefix)+4||n>=scope_path_capacity||std::strncmp(path,prefix,sizeof(prefix)-1)||std::strcmp(path+n-4,".gsi"))return false;
    const char* name=path+sizeof(prefix)-1;if(*name=='.')return false;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(name);*p;++p)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-'||*p=='.'))return false;
    return !std::strstr(name,"..");
}
bool search_hit_precedes(const SearchHit& a,const SearchHit& b){if(a.score!=b.score)return a.score>b.score;if(a.distance_m!=b.distance_m)return a.distance_m<b.distance_m;int c=std::strcmp(a.location.name,b.location.name);if(c)return c<0;if(a.location.point.lat_e7!=b.location.point.lat_e7)return a.location.point.lat_e7<b.location.point.lat_e7;return a.location.point.lon_e7<b.location.point.lon_e7;}
void merge_search_hit(SearchHit* hits,unsigned cap,unsigned& n,const SearchHit& h){
    if(!hits||!cap||n>cap)return;
    for(unsigned i=0;i<n;++i)if(h.location.source==hits[i].location.source&&h.location.point.lat_e7==hits[i].location.point.lat_e7&&h.location.point.lon_e7==hits[i].location.point.lon_e7&&!std::strcmp(h.location.name,hits[i].location.name)){
        if(!search_hit_precedes(h,hits[i]))return;for(unsigned j=i;j+1<n;++j)hits[j]=hits[j+1];--n;break;}
    unsigned i=0;while(i<n&&!search_hit_precedes(h,hits[i]))++i;if(i==cap)return;if(n<cap)++n;for(unsigned j=n-1;j>i;--j)hits[j]=hits[j-1];hits[i]=h;
}
bool search_index_file(const char* path,const char* query,const RoutePoint* nearby,SearchHit* hits,unsigned cap,unsigned& count,SearchReport& report,SearchCancel cancel,void* context){
    if(!valid_search_index_path(path)||!query||!*query||std::strlen(query)>127||!hits||!cap||cap>search_result_limit||count>cap)return false;
    auto f=SD.open(path,FILE_READ);if(!f)return false;
    uint8_t header[search_header_bytes]{};bool ok=f.read(header,sizeof(header))==sizeof(header)&&!std::memcmp(header,"GSI1",4)&&u32(header+4)==1&&u32(header+8)==search_record_bytes&&u32(header+12)<=search_record_limit&&f.size()==search_header_bytes+uint64_t(u32(header+12))*search_record_bytes;
    for(unsigned i=20;ok&&i<32;++i)if(header[i])ok=false;
    if(!ok){f.close();++report.invalid;return false;}
    auto* scratch=storage_allocate(4096);auto* mem=storage_allocate(sizeof(SearchHit)*cap<1024?1024:sizeof(SearchHit)*cap);
    if(!scratch||!mem){std::free(scratch);std::free(mem);f.close();report.limited=true;return false;}
    auto* staged=static_cast<SearchHit*>(mem);for(unsigned i=0;i<cap;++i)new(staged+i) SearchHit{};
    unsigned found=0,records=u32(header+12),matched=0;uint32_t sum=2166136261u;
    auto* bytes=static_cast<uint8_t*>(scratch);
    for(unsigned i=0;ok&&i<records;){
        if(cancel&&cancel(context)){report.cancelled=true;ok=false;break;}
        unsigned n=std::min(16u,records-i);size_t len=n*search_record_bytes;
        if(f.read(bytes,len)!=len){ok=false;break;}sum=hash(sum,bytes,len);
        for(unsigned j=0;j<n;++j){SearchHit hit;++report.scanned;if(!decode(bytes+j*search_record_bytes,hit)){ok=false;break;}hit.score=score(hit,query);if(!hit.score)continue;++matched;
            if(nearby){double d=route_distance(route_coordinate(*nearby),route_coordinate(hit.location.point));if(std::isfinite(d)&&d>=0&&d<UINT32_MAX)hit.distance_m=uint32_t(d);}
            merge_search_hit(staged,cap,found,hit);}
        i+=n;
    }
    f.close();ok=ok&&sum==u32(header+16);if(ok){for(unsigned i=0;i<found;++i)merge_search_hit(hits,cap,count,staged[i]);++report.files;report.matched+=matched;}else if(!report.cancelled)++report.invalid;
    std::free(mem);std::free(scratch);return ok;
}
}
