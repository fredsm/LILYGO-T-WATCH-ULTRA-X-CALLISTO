#include "map_online_cache.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
namespace maps {
namespace {
constexpr char directory[]="/map-cache";
struct Header {
    uint32_t magic=0x4d435031;
    uint32_t size=0;
    TileKey key{};
    char url[256]{};
    char attribution[128]{};
};
bool eligible(const OnlineConfig& c,TileKey k){
    if(!c.selected||c.type!=OnlineType::PNG||!c.cache_enabled||!c.url[0]||!valid_online_config(c))return false;
    if(k.z<c.min_zoom||k.z>c.max_zoom)return false;
    const int n=1<<k.z;return k.x>=0&&k.x<n&&k.y>=0&&k.y<n;
}
uint32_t hash(uint32_t h,const void* data,size_t n){
    auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;
}
void path(const OnlineConfig& c,TileKey k,char* out,size_t cap){
    uint32_t h=hash(2166136261u,c.url,std::strlen(c.url));
    h=hash(h,&k.z,sizeof(k.z));h=hash(h,&k.x,sizeof(k.x));h=hash(h,&k.y,sizeof(k.y));
    std::snprintf(out,cap,"%s/%03u.tile",directory,unsigned(h%online_cache_slots));
}
bool remove_if_present(const char* p){return !SD.exists(p)||SD.remove(p);}
}
TileStatus online_cache_read(const OnlineConfig& c,TileKey k,uint8_t*& data,size_t& bytes){
    data=nullptr;bytes=0;if(!eligible(c,k))return TileStatus::Missing;
    char p[48];path(c,k,p,sizeof(p));auto file=SD.open(p,FILE_READ);if(!file)return TileStatus::Missing;
    Header h;bool ok=file.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&
        h.magic==0x4d435031&&h.size>=45&&h.size<=max_png_bytes&&file.size()==sizeof(h)+h.size&&
        h.key==k&&std::memchr(h.url,0,sizeof(h.url))&&std::memchr(h.attribution,0,sizeof(h.attribution))&&
        !std::strcmp(h.url,c.url)&&!std::strcmp(h.attribution,c.attribution);
    if(!ok){file.close();return TileStatus::Missing;}
    auto* buf=static_cast<uint8_t*>(storage_allocate(h.size<1024?1024:h.size));if(!buf){file.close();return TileStatus::Retry;}
    size_t used=0;while(used<h.size){size_t room=h.size-used;size_t n=file.read(buf+used,room<4096?room:4096);if(!n||n>room)break;used+=n;}
    file.close();if(used!=h.size){std::free(buf);return TileStatus::Invalid;}
    data=buf;bytes=used;return TileStatus::Ready;
}
bool online_cache_write(const OnlineConfig& c,TileKey k,const uint8_t* data,size_t bytes){
    if(!eligible(c,k)||!data||bytes<45||bytes>max_png_bytes)return false;
    if(!SD.exists(directory)&&!SD.mkdir(directory))return false;
    char dest[48];path(c,k,dest,sizeof(dest));constexpr char tmp[]="/map-cache/pending.tmp";
    if(!remove_if_present(tmp))return false;
    Header h;h.key=k;h.size=bytes;std::snprintf(h.url,sizeof(h.url),"%s",c.url);std::snprintf(h.attribution,sizeof(h.attribution),"%s",c.attribution);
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
    for(unsigned i=0;i<online_cache_slots;++i){char p[48];std::snprintf(p,sizeof(p),"%s/%03u.tile",directory,i);if(!remove_if_present(p))ok=false;}
    return ok;
}
}
