#include "map_online_config.h"
#include <Preferences.h>
#include <cstring>
#include <cstdio>
namespace maps {
namespace {
bool template_valid(const char* url){
    if(std::strncmp(url,"https://",8))return false;
    const char* host=url+8;const char* end=std::strchr(host,'/');
    if(!end||end==host)return false;
    for(const char* p=host;p<end;++p){
        unsigned char c=*p;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return false;
    }
    unsigned seen=0;
    for(const char* p=end;*p;++p){
        unsigned char c=*p;
        if(c<=32||c>=127||c=='#'||c=='\\'||c=='@'||c=='?'||c=='%')return false;
        if(c=='{'){
            if(!p[1]||!p[2]||p[2]!='}')return false;
            unsigned bit=p[1]=='z'?1:p[1]=='x'?2:p[1]=='y'?4:0;
            if(!bit||(seen&bit))return false;seen|=bit;p+=2;
        }else if(c=='}')return false;
    }
    return seen==7;
}
}
bool valid_https_map_url(const char* url){
    if(!url||std::strncmp(url,"https://",8))return false;
    const char* host=url+8;const char* end=std::strchr(host,'/');if(!end||end==host)return false;
    for(const char* p=host;p<end;++p){unsigned char c=*p;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return false;}
    for(const char* p=end;*p;++p){unsigned char c=*p;if(c<=32||c>=127||c=='#'||c=='\\'||c=='@'||c=='?'||c=='%'||c=='{'||c=='}')return false;}
    return true;
}
bool valid_online_config(const OnlineConfig& c){
    if(c.version!=1||c.cache_enabled>1||c.selected>1||unsigned(c.type)>unsigned(OnlineType::PMTiles)||unsigned(c.mode)>unsigned(Connectivity::Online)||c.min_zoom>c.max_zoom||c.max_zoom>max_zoom||
       !std::memchr(c.url,0,sizeof(c.url))||!std::memchr(c.attribution,0,sizeof(c.attribution)))return false;
    for(const char* p=c.attribution;*p;++p)if(static_cast<unsigned char>(*p)<32||static_cast<unsigned char>(*p)==127)return false;
    if(!c.url[0])return c.mode==Connectivity::Offline||!c.selected;
    return (c.type==OnlineType::PMTiles?valid_https_map_url(c.url):template_valid(c.url))&&c.attribution[0];
}
bool load_online_provider(unsigned slot,OnlineConfig& c){
    c=OnlineConfig{};if(slot>=online_provider_count)return false;if(slot)c.selected=0;
    Preferences p;if(!p.begin("map-online",true))return false;
    const char* key=slot?"provider2":"config";const size_t n=p.getBytesLength(key);
    const bool known=n==sizeof(c)||n==offsetof(OnlineConfig,type)||n==offsetof(OnlineConfig,cache_enabled);
    bool ok=known&&p.getBytes(key,&c,n)==n&&valid_online_config(c);
    p.end();if(!ok){c=OnlineConfig{};if(slot)c.selected=0;}return ok;
}
bool save_online_provider(unsigned slot,const OnlineConfig& c){
    if(slot>=online_provider_count||!valid_online_config(c))return false;Preferences p;if(!p.begin("map-online",false))return false;
    bool ok=p.putBytes(slot?"provider2":"config",&c,sizeof(c))==sizeof(c);p.end();return ok;
}
bool load_online_config(OnlineConfig& c){return load_online_provider(0,c);}
bool save_online_config(const OnlineConfig& c){return save_online_provider(0,c);}
bool online_eligible(const OnlineConfig& c,TileKey k,bool raster_allowed){
    if(!c.selected||(!raster_allowed&&c.type==OnlineType::PNG)||c.mode==Connectivity::Offline||!valid_online_config(c)||k.z<c.min_zoom||k.z>c.max_zoom)return false;
    int n=1<<k.z;return k.x>=0&&k.x<n&&k.y>=0&&k.y<n;
}
bool online_tile_url(const OnlineConfig& c,TileKey key,char* out,size_t cap){
    if(!out||!cap)return false;out[0]=0;
    if(!online_eligible(c,key,true))return false;
    if(c.type==OnlineType::PMTiles){int n=std::snprintf(out,cap,"%s",c.url);return n>=0&&size_t(n)<cap;}
    size_t used=0;
    for(const char* p=c.url;*p;++p){
        if(*p=='{'){
            int value=p[1]=='z'?key.z:p[1]=='x'?key.x:key.y;
            int n=std::snprintf(out+used,cap-used,"%d",value);
            if(n<0||size_t(n)>=cap-used){out[0]=0;return false;}used+=size_t(n);p+=2;
        }else{
            if(used+1>=cap){out[0]=0;return false;}out[used++]=*p;out[used]=0;
        }
    }
    return true;
}
const char* connectivity_name(Connectivity m){switch(m){case Connectivity::Auto:return "Auto (offline first)";case Connectivity::Online:return "Online (network first)";default:return "Offline";}}
}
