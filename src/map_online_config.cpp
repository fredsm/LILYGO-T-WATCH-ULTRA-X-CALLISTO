#include "map_online_config.h"
#include "map_profile_config.h"
#include "storage_manager.h"
#include <cstdlib>
#include <new>
#include "flash_preferences.h"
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
SourceRole online_source_role(const OnlineConfig& c){
    if(c.role==SourceRole::VectorOverlay||c.role==SourceRole::RasterOverlay)return c.role;
    return SourceRole::Base;
}
bool online_source_allowed(const OnlineConfig& c,bool allow_raster,bool allow_vector){
    if(!valid_online_config(c)||!c.selected||!c.url[0]||!c.opacity)return false;
    if(c.type==OnlineType::PNG||c.role==SourceRole::RasterOverlay)return allow_raster;
    if(c.type==OnlineType::MVT||c.role==SourceRole::VectorOverlay)return allow_vector;
    return allow_raster&&allow_vector; // unknown archive encoding
}
bool online_source_covers(const OnlineConfig& c,TileKey k,bool allow_raster,bool allow_vector){
    if(!online_source_allowed(c,allow_raster,allow_vector)||k.z<c.min_zoom||k.z>c.max_zoom)return false;
    const int n=1<<k.z;return k.x>=0&&k.x<n&&k.y>=0&&k.y<n;
}
bool online_source_precedes(const OnlineConfig& a,unsigned ai,const OnlineConfig& b,unsigned bi,SourceRole role){
    // Exclusive groups use priority; additive overlay layers use display order.
    if(role!=SourceRole::Base&&a.group!=b.group&&a.order!=b.order)return a.order<b.order;
    if(a.priority!=b.priority)return a.priority>b.priority;
    if(role!=SourceRole::Base&&a.order!=b.order)return a.order<b.order;
    return ai<bi;
}
bool valid_online_config(const OnlineConfig& c){
    if(!valid_map_auth(c.auth)||c.version!=1||c.cache_enabled>1||c.selected>1||unsigned(c.role)>unsigned(SourceRole::RasterOverlay)||c.priority>100||c.group>4||c.opacity>100||c.order>7||unsigned(c.type)>unsigned(OnlineType::PMTiles)||unsigned(c.mode)>unsigned(Connectivity::Online)||c.min_zoom>c.max_zoom||c.max_zoom>max_zoom||
       !std::memchr(c.url,0,sizeof(c.url))||!std::memchr(c.attribution,0,sizeof(c.attribution)))return false;
    if((c.type==OnlineType::PNG&&c.role==SourceRole::VectorOverlay)||(c.type==OnlineType::MVT&&c.role==SourceRole::RasterOverlay))return false;
    for(const char* p=c.attribution;*p;++p)if(static_cast<unsigned char>(*p)<32||static_cast<unsigned char>(*p)==127)return false;
    if(!c.url[0])return c.mode==Connectivity::Offline||!c.selected;
    return (c.type==OnlineType::PMTiles?valid_https_map_url(c.url):template_valid(c.url))&&c.attribution[0];
}
bool load_online_provider(unsigned slot,OnlineConfig& c){
    c=OnlineConfig{};if(slot>=online_provider_count)return false;if(slot)c.selected=0;
    if(!slot){auto* p=static_cast<MapProfileConfig*>(storage_allocate(sizeof(MapProfileConfig)));if(p){new(p) MapProfileConfig{};bool ok=load_active_profile_config(*p);if(ok)c=p->online;std::free(p);if(ok)return true;}if(!map_active_config_fallback_allowed())return false;}
    FlashPreferences p;if(!p.begin("map-online",true))return false;
    const char* key=slot?"provider2":"config";const size_t n=p.getBytesLength(key);
    const bool known=n==sizeof(c)||n==offsetof(OnlineConfig,auth)||n==offsetof(OnlineConfig,role)||n==offsetof(OnlineConfig,type)||n==offsetof(OnlineConfig,cache_enabled);
    bool ok=known&&p.getBytes(key,&c,n)==n&&valid_online_config(c);
    p.end();if(!ok){c=OnlineConfig{};if(slot)c.selected=0;}return ok;
}
bool save_online_provider(unsigned slot,const OnlineConfig& c){
    if(slot>=online_provider_count||!valid_online_config(c))return false;
    if(!slot){auto profile=map_config_scratch<MapProfileConfig>();if(!profile)return false;if(load_active_profile_config(*profile)){profile->online=c;return save_active_profile_config(*profile);}if(!map_active_config_fallback_allowed())return false;}
    FlashPreferences p;if(!p.begin("map-online",false))return false;
    bool ok=p.putBytes(slot?"provider2":"config",&c,sizeof(c))==sizeof(c);p.end();return ok;
}
bool load_online_config(OnlineConfig& c){return load_online_provider(0,c);}
bool save_online_config(const OnlineConfig& c){return save_online_provider(0,c);}
bool online_eligible(const OnlineConfig& c,TileKey k,bool raster_allowed){
    return c.mode!=Connectivity::Offline&&online_source_covers(c,k,raster_allowed,true);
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
