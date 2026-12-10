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
bool valid_online_config(const OnlineConfig& c){
    if(c.version!=1||c.cache_enabled>1||unsigned(c.mode)>unsigned(Connectivity::Online)||c.min_zoom>c.max_zoom||c.max_zoom>max_zoom||
       !std::memchr(c.url,0,sizeof(c.url))||!std::memchr(c.attribution,0,sizeof(c.attribution)))return false;
    for(const char* p=c.attribution;*p;++p)if(static_cast<unsigned char>(*p)<32||static_cast<unsigned char>(*p)==127)return false;
    if(!c.url[0])return c.mode==Connectivity::Offline;
    return template_valid(c.url)&&c.attribution[0];
}
bool load_online_config(OnlineConfig& c){
    c=OnlineConfig{};Preferences p;if(!p.begin("map-online",true))return false;
    const size_t n=p.getBytesLength("config");
    const bool known=n==sizeof(c)||n==offsetof(OnlineConfig,cache_enabled);
    bool ok=known&&p.getBytes("config",&c,n)==n&&valid_online_config(c);
    p.end();if(!ok)c=OnlineConfig{};return ok;
}
bool save_online_config(const OnlineConfig& c){
    if(!valid_online_config(c))return false;Preferences p;if(!p.begin("map-online",false))return false;
    bool ok=p.putBytes("config",&c,sizeof(c))==sizeof(c);p.end();return ok;
}
bool online_eligible(const OnlineConfig& c,TileKey k,bool raster_allowed){
    if(!raster_allowed||c.mode==Connectivity::Offline||!valid_online_config(c)||k.z<c.min_zoom||k.z>c.max_zoom)return false;
    int n=1<<k.z;return k.x>=0&&k.x<n&&k.y>=0&&k.y<n;
}
bool online_tile_url(const OnlineConfig& c,TileKey key,char* out,size_t cap){
    if(!out||!cap)return false;out[0]=0;
    if(!online_eligible(c,key,true))return false;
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
