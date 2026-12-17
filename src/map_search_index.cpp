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
void write32(uint8_t* p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=uint8_t(n>>(8*i));}
int32_t i32(const uint8_t* p){uint32_t n=u32(p);int32_t out;std::memcpy(&out,&n,4);return out;}
constexpr uint32_t seed=2166136261u;
uint32_t hash(uint32_t h,const uint8_t* p,size_t n){while(n--)h=(h^*p++)*16777619u;return h;}
uint32_t hash_number(uint32_t h,uint32_t n){uint8_t b[4];write32(b,n);return hash(h,b,4);}
unsigned char lower(unsigned char c){return c>='A'&&c<='Z'?c+32:c;}
bool word(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c>=128;}
// Normalization deliberately ASCII-only, preserves UTF-8 bytes. Punctuation separates words.
bool next_word(const char*& p,char* out,bool* truncated=nullptr){
    while(*p&&!word(*p))++p;if(!*p)return false;
    unsigned n=0;while(*p&&word(*p)){if(n<search_token_bytes-1)out[n++]=char(lower(*p));else if(truncated)*truncated=true;++p;}out[n]=0;return true;
}
struct Query {char words[16][search_token_bytes]{};unsigned count=0,anchor=0;};
bool parse_query(const char* s,Query& q){
    char t[search_token_bytes];bool truncated=false;while(next_word(s,t,&truncated)){if(truncated)return false;
        bool dupe=false;for(unsigned i=0;i<q.count;++i)if(!std::strcmp(t,q.words[i])){dupe=true;break;}if(dupe)continue;
        if(q.count==16)return false;
        std::strcpy(q.words[q.count],t);if(std::strlen(t)>std::strlen(q.words[q.anchor]))q.anchor=q.count;++q.count;
    }return q.count!=0;
}
bool has_word(const char* s,const char* q){char t[search_token_bytes];size_t n=std::strlen(q);while(next_word(s,t))if(!std::strncmp(t,q,n))return true;return false;}
bool exact(const char* a,const char* b){while(*a&&*b&&lower(*a)==lower(*b)){++a;++b;}return !*a&&!*b;}
unsigned score(const SearchHit& h,const Query& q,const char* original){
    bool all_name=true,all_address=true,all_category=true;
    for(unsigned i=0;i<q.count;++i){auto* t=q.words[i];bool n=has_word(h.location.name,t),a=has_word(h.address,t),c=has_word(h.category,t);if(!n&&!a&&!c)return 0;all_name&=n;all_address&=a;all_category&=c;}
    if(exact(h.location.name,original))return 100;if(exact(h.address,original))return 95;
    return all_name?80:all_address?65:all_category?40:60;
}
bool valid_text(const uint8_t* p,size_t n){for(size_t i=0;i<n;++i)if(p[i]<32||p[i]==127)return false;return true;}
bool read_at(File& f,uint32_t offset,uint8_t* b,size_t n){return uint64_t(offset)+n<=f.size()&&f.seek(offset)&&f.read(b,n)==n;}
struct Index {uint32_t size=0,records=0,tokens=0,postings=0,dict=0,post=0,dir=0,blob=0;};
bool read_header(File& f,Index& x){
    uint8_t h[search_header_bytes];if(!read_at(f,0,h,sizeof(h))||std::memcmp(h,"GSI2",4)||u32(h+4)!=2||u32(h+60)!=hash(seed,h,60))return false;
    x={u32(h+8),u32(h+12),u32(h+16),u32(h+20),u32(h+24),u32(h+28),u32(h+32),u32(h+36)};
    for(unsigned i=40;i<60;++i)if(h[i])return false;
    return x.size==f.size()&&x.records<=search_record_limit&&x.tokens<=search_token_limit&&x.postings<=search_posting_limit&&
        x.dict==search_header_bytes&&uint64_t(x.dict)+uint64_t(x.tokens)*search_token_entry_bytes==x.post&&
        uint64_t(x.post)+uint64_t(x.postings)*search_posting_bytes==x.dir&&uint64_t(x.dir)+uint64_t(x.records)*search_directory_bytes==x.blob&&x.blob<=x.size&&
        (!x.records?(!x.tokens&&!x.postings&&x.blob==x.size):(x.tokens&&x.postings&&uint64_t(x.records)*13<=x.size-x.blob));
}
struct Token {char key[search_token_bytes]{};uint32_t first=0,count=0;};
bool token(File& f,const Index& x,uint32_t i,Token& t){
    uint8_t b[search_token_entry_bytes];if(i>=x.tokens||!read_at(f,x.dict+i*search_token_entry_bytes,b,sizeof(b))||u32(b+40)!=hash_number(hash(seed,b,40),i))return false;
    auto* end=static_cast<uint8_t*>(std::memchr(b,0,search_token_bytes));if(!end||end==b)return false;
    for(auto* p=b;p<end;++p)if(!word(*p)||lower(*p)!=*p)return false;
    for(auto* p=end;p<b+search_token_bytes;++p)if(*p)return false;
    std::memcpy(t.key,b,search_token_bytes);t.first=u32(b+32);t.count=u32(b+36);return t.count&&uint64_t(t.first)+t.count<=x.postings;
}
bool record(File& f,const Index& x,uint32_t id,SearchHit& hit){
    uint8_t d[search_directory_bytes],b[search_max_record_bytes];
    if(id>=x.records||!read_at(f,x.dir+id*search_directory_bytes,d,sizeof(d)))return false;
    uint32_t off=u32(d),n=u32(d+4);if(n<13||n>sizeof(b)||uint64_t(x.blob)+off+n>x.size||!read_at(f,x.blob+off,b,n))return false;
    if(u32(d+8)!=hash(hash_number(hash(seed,d,8),id),b,n))return false;
    int32_t lat=i32(b),lon=i32(b+4);unsigned name=b[9],address=b[10],category=b[11];
    if(lat<-900000000||lat>900000000||lon<-1800000000||lon>1800000000||b[8]>4||!name||name>=64||address>=128||category>=32||12+name+address+category!=n||!valid_text(b+12,n-12))return false;
    hit=SearchHit{};hit.location.point={lat,lon,false};hit.location.source=LocationSource::Map;hit.kind=SearchKind(b[8]);
    std::memcpy(hit.location.name,b+12,name);std::memcpy(hit.address,b+12+name,address);std::memcpy(hit.category,b+12+name+address,category);return true;
}
}
bool valid_search_index_path(const char* path){
    if(!path)return false;constexpr char prefix[]="/maps/index/search/";size_t n=std::strlen(path);
    if(n<=sizeof(prefix)+4||n>=scope_path_capacity||std::strncmp(path,prefix,sizeof(prefix)-1)||std::strcmp(path+n-5,".gsi2"))return false;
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
    auto stop=[&](){if(cancel&&cancel(context)){report.cancelled=true;return true;}return false;};if(stop())return false;if(report.examined>=search_candidate_limit){report.limited=true;return false;}
    Query q;if(!parse_query(query,q)){report.limited=true;return false;}
    auto f=SD.open(path,FILE_READ);if(!f)return false;Index x;
    if(!read_header(f,x)){f.close();++report.invalid;return false;}
    if(!x.records){f.close();++report.files;return true;}
    // Longest normalized query word anchors the prefix lookup; all words must match a candidate.
    const char* anchor=q.words[q.anchor];size_t prefix=std::strlen(anchor);uint32_t lo=0,hi=x.tokens;Token t;bool ok=true;
    while(lo<hi){if(stop()){ok=false;break;}uint32_t mid=lo+(hi-lo)/2;if(!token(f,x,mid,t)){ok=false;break;}if(std::strcmp(t.key,anchor)<0)lo=mid+1;else hi=mid;}
    if(!ok){f.close();if(!report.cancelled)++report.invalid;return false;}
    if(lo==x.tokens){f.close();++report.files;return true;}
    if(!token(f,x,lo,t)){f.close();++report.invalid;return false;}
    if(std::strncmp(t.key,anchor,prefix)){f.close();++report.files;return true;}
    size_t seen_bytes=(x.records+7)/8;auto* seen=static_cast<uint8_t*>(storage_allocate(std::max<size_t>(1024,seen_bytes)));
    auto* staged=static_cast<SearchHit*>(storage_allocate(std::max<size_t>(1024,sizeof(SearchHit)*cap)));
    if(!seen||!staged){std::free(seen);std::free(staged);f.close();report.limited=true;return false;}
    std::memset(seen,0,seen_bytes);for(unsigned i=0;i<cap;++i)new(staged+i) SearchHit{};
    unsigned found=0,matched=0,scanned=0,terms=0;bool capped=false;char previous[search_token_bytes]{};
    for(uint32_t i=lo;i<x.tokens&&ok;++i){
        if(stop()){ok=false;break;}if(!token(f,x,i,t)||(*previous&&std::strcmp(previous,t.key)>=0)){ok=false;break;}
        if(std::strncmp(t.key,anchor,prefix))break;if(terms++>=search_prefix_limit){report.limited=true;break;}std::strcpy(previous,t.key);
        for(uint32_t j=0;j<t.count;){
            if(stop()){ok=false;break;}uint8_t block[64*search_posting_bytes];unsigned n=std::min<uint32_t>(64,t.count-j);
            if(!read_at(f,x.post+(t.first+j)*search_posting_bytes,block,n*search_posting_bytes)){ok=false;break;}
            for(unsigned k=0;k<n;++k){
                if(stop()){ok=false;break;}if(report.examined>=search_candidate_limit){report.limited=true;capped=true;break;}++report.examined;
                auto* b=block+k*search_posting_bytes;uint32_t id=u32(b);if(id>=x.records||u32(b+4)!=hash_number(hash_number(hash(seed,b,4),i),t.first+j+k)){ok=false;break;}
                auto bit=uint8_t(1u<<(id&7));if(seen[id/8]&bit)continue;seen[id/8]|=bit;SearchHit hit;
                if(!record(f,x,id,hit)){ok=false;break;}++scanned;hit.score=score(hit,q,query);if(!hit.score)continue;++matched;
                if(nearby){double d=route_distance(route_coordinate(*nearby),route_coordinate(hit.location.point));if(std::isfinite(d)&&d>=0&&d<UINT32_MAX)hit.distance_m=uint32_t(d);}
                merge_search_hit(staged,cap,found,hit);
            }
            if(!ok||capped)break;j+=n;
        }
        if(capped)break;
    }
    f.close();if(stop())ok=false;report.scanned+=scanned;
    if(ok){for(unsigned i=0;i<found;++i)merge_search_hit(hits,cap,count,staged[i]);++report.files;report.matched+=matched;}else if(!report.cancelled)++report.invalid;
    std::free(seen);std::free(staged);return ok;
}
}
