#include "map_online_cache.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <strings.h>
#include <algorithm>
#include "map_png_decoder.h"
#include "map_vector_renderer.h"
namespace maps {
namespace {
constexpr char directory[]="/map-cache";
struct Header {
    uint32_t magic=0x4d435032;
    uint32_t size=0;
    TileKey key{};
    char url[256]{};
    char attribution[128]{};
    uint32_t stored=0,ttl=0,checksum=0;
    OnlineType type=OnlineType::PNG;
};
bool eligible(const OnlineConfig& c,TileKey k){
    if(map_auth_active(c.auth)||!c.selected||c.type==OnlineType::PMTiles||!c.cache_enabled||!c.url[0]||!valid_online_config(c))return false;
    if(k.z<c.min_zoom||k.z>c.max_zoom)return false;
    const int n=1<<k.z;return k.x>=0&&k.x<n&&k.y>=0&&k.y<n;
}
uint32_t hash(uint32_t h,const void* data,size_t n){
    auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;
}
void path(const OnlineConfig& c,TileKey k,char* out,size_t cap){
    uint32_t h=hash(2166136261u,c.url,std::strlen(c.url));
    h=hash(h,&c.type,sizeof(c.type));h=hash(h,&k.z,sizeof(k.z));h=hash(h,&k.x,sizeof(k.x));h=hash(h,&k.y,sizeof(k.y));
    std::snprintf(out,cap,"%s/%03u.tile",directory,unsigned(h%online_cache_slots));
}
bool valid_size(OnlineType type,size_t bytes){return bytes>= (type==OnlineType::PNG?45u:1u)&&bytes<=max_png_bytes;}
bool remove_if_present(const char* p){return !SD.exists(p)||SD.remove(p);}
}
TileStatus decode_online_vector(const uint8_t* data,size_t bytes,int zoom,uint16_t*& pixels){
    pixels=nullptr;if(!data||!bytes||bytes>max_png_bytes)return TileStatus::Invalid;
    if(bytes>=2&&data[0]==0x1f&&data[1]==0x8b){uint8_t* raw=nullptr;size_t n=0;auto st=inflate_gzip(data,bytes,max_png_bytes,raw,n);if(st==TileStatus::Ready)st=render_vector(raw,n,zoom,pixels);std::free(raw);return st;}
    return render_vector(data,bytes,zoom,pixels);
}
uint32_t cache_epoch_now(){auto t=std::time(nullptr);return t>=1577836800&&uint64_t(t)<=UINT32_MAX?uint32_t(t):0;}
bool cache_fresh(uint32_t stored,uint32_t ttl,uint32_t now){return stored&&ttl&&ttl<=online_cache_max_ttl&&now>=stored&&now-stored<ttl;}
namespace {
bool decimal(const char* p,size_t n,uint32_t& out){
    if(n>=2&&p[0]=='"'&&p[n-1]=='"'){++p;n-=2;}if(!n)return false;
    uint32_t value=0;for(size_t i=0;i<n;++i){if(p[i]<'0'||p[i]>'9')return false;unsigned d=p[i]-'0';if(value>(UINT32_MAX-d)/10)return false;value=value*10+d;}out=value;return true;
}
bool token(const char* p,size_t n,const char* word){return n==std::strlen(word)&&!strncasecmp(p,word,n);}
}
void cache_control(CacheFreshness& p,const char* name,const char* value){
    if(!name||!value)return;
    if(!strcasecmp(name,"Age")){uint32_t age;if(!decimal(value,std::strlen(value),age))p.prohibited=true;else p.age=std::max(p.age,age);return;}
    if(!strcasecmp(name,"Vary")||!strcasecmp(name,"Pragma")||!strcasecmp(name,"Set-Cookie")){p.prohibited=true;return;}
    if(!strcasecmp(name,"Expires")){if(!p.explicit_age)p.ttl=0;return;}
    if(strcasecmp(name,"Cache-Control"))return;
    while(*value){
        while(*value==' '||*value=='\t'||*value==',')++value;if(!*value)break;
        const char* end=std::strchr(value,',');if(!end)end=value+std::strlen(value);
        const char* stop=end;while(stop>value&&(stop[-1]==' '||stop[-1]=='\t'))--stop;
        const char* eq=value;while(eq<stop&&*eq!='=')++eq;
        const char* keyend=eq;while(keyend>value&&(keyend[-1]==' '||keyend[-1]=='\t'))--keyend;
        size_t n=keyend-value;
        if(token(value,n,"no-store")||token(value,n,"no-cache")||token(value,n,"private"))p.prohibited=true;
        else if(token(value,n,"max-age")){
            const char* arg=eq<stop?eq+1:stop;while(arg<stop&&(*arg==' '||*arg=='\t'))++arg;
            uint32_t ttl;if(!decimal(arg,stop-arg,ttl))p.prohibited=true;else{ttl=std::min(ttl,online_cache_max_ttl);p.ttl=p.explicit_age?std::min(p.ttl,ttl):ttl;p.explicit_age=true;}
        }else if(token(value,n,"must-revalidate")||token(value,n,"proxy-revalidate")){ /* expiry is enforced for all entries */ }
        value=end;
    }
}
uint32_t cache_remaining(const CacheFreshness& p){return !p.prohibited&&p.ttl>p.age?p.ttl-p.age:0;}
TileStatus online_cache_read(const OnlineConfig& c,TileKey k,uint8_t*& data,size_t& bytes){
    data=nullptr;bytes=0;if(!eligible(c,k))return TileStatus::Missing;
    char p[48];path(c,k,p,sizeof(p));auto file=SD.open(p,FILE_READ);if(!file)return TileStatus::Missing;
    Header h;bool ok=file.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&
        h.magic==0x4d435032&&h.type==c.type&&valid_size(h.type,h.size)&&cache_fresh(h.stored,h.ttl,cache_epoch_now())&&file.size()==sizeof(h)+h.size&&
        h.key==k&&std::memchr(h.url,0,sizeof(h.url))&&std::memchr(h.attribution,0,sizeof(h.attribution))&&
        !std::strcmp(h.url,c.url)&&!std::strcmp(h.attribution,c.attribution);
    if(!ok){file.close();return TileStatus::Missing;}
    auto* buf=static_cast<uint8_t*>(storage_allocate(h.size<1024?1024:h.size));if(!buf){file.close();return TileStatus::Retry;}
    size_t used=0;while(used<h.size){size_t room=h.size-used;size_t n=file.read(buf+used,room<4096?room:4096);if(!n||n>room)break;used+=n;}
    file.close();if(used!=h.size||hash(2166136261u,buf,used)!=h.checksum){std::free(buf);return TileStatus::Invalid;}
    data=buf;bytes=used;return TileStatus::Ready;
}
bool online_cache_write(const OnlineConfig& c,TileKey k,const uint8_t* data,size_t bytes,uint32_t ttl,uint32_t stored){
    if(!stored)stored=cache_epoch_now();
    if(!eligible(c,k)||!data||!valid_size(c.type,bytes)||!cache_fresh(stored,ttl,cache_epoch_now()))return false;
    if(!SD.exists(directory)&&!SD.mkdir(directory))return false;
    char dest[48];path(c,k,dest,sizeof(dest));constexpr char tmp[]="/map-cache/pending.tmp";
    if(!remove_if_present(tmp))return false;
    Header h;h.key=k;h.size=bytes;h.type=c.type;h.stored=stored;h.ttl=ttl;h.checksum=hash(2166136261u,data,bytes);std::snprintf(h.url,sizeof(h.url),"%s",c.url);std::snprintf(h.attribution,sizeof(h.attribution),"%s",c.attribution);
    auto file=SD.open(tmp,FILE_WRITE);if(!file)return false;
    bool ok=file.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h);
    for(size_t used=0;ok&&used<bytes;){size_t chunk=bytes-used;if(chunk>4096)chunk=4096;ok=file.write(data+used,chunk)==chunk;used+=chunk;}
    file.flush();ok=ok&&file.size()==sizeof(h)+bytes;file.close();
    if(!ok){remove_if_present(tmp);return false;}
    if(!remove_if_present(dest)||!SD.rename(tmp,dest)){remove_if_present(tmp);return false;}
    return true;
}
bool online_cache_clear(){
    bool ok=remove_if_present("/map-cache/pending.tmp");
    if(!remove_if_present("/map-cache/range.tmp"))ok=false;
    for(unsigned i=0;i<64;++i){char p[48];std::snprintf(p,sizeof(p),"/map-cache/r%02u.bin",i);if(!remove_if_present(p))ok=false;}
    for(unsigned i=0;i<online_cache_slots;++i){char p[48];std::snprintf(p,sizeof(p),"%s/%03u.tile",directory,i);if(!remove_if_present(p))ok=false;}
    return ok;
}
}
