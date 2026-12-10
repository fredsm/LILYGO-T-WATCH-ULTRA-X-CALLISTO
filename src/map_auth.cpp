#include "map_auth.h"
#include <cstring>
#include <strings.h>
namespace maps {
bool valid_map_auth(const MapAuth& a){
    if(!std::memchr(a.reference,0,sizeof(a.reference)))return false;
    if(!a.reference[0])return true;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(a.reference);*p;++p)
        if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='-'||*p=='_'||*p=='.'||*p=='%'))return false;
    return true;
}
bool map_auth_active(const MapAuth& a){return a.reference[0]!=0;}
bool map_auth_equal(const MapAuth& a,const MapAuth& b){return valid_map_auth(a)&&valid_map_auth(b)&&!std::strcmp(a.reference,b.reference);}
bool map_auth_origin(const char* url,char* out,size_t cap){
    if(!url||!out||!cap||std::strncmp(url,"https://",8))return false;
    const char* end=std::strchr(url+8,'/');if(!end||end==url+8||size_t(end-url)>=cap)return false;
    for(const char* p=url+8;p<end;++p){unsigned char c=*p;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return false;}
    size_t n=end-url;std::memcpy(out,url,n);out[n]=0;return true;
}
bool map_auth_header_name(const char* n){
    if(!n||!*n||std::strlen(n)>32)return false;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(n);*p;++p)
        if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='-'))return false;
    const char* blocked[]={"Host","Range","If-Match","If-None-Match","If-Range","If-Modified-Since","If-Unmodified-Since","Content-Length","Content-Type","Content-Encoding","Transfer-Encoding","Connection","Proxy-Authorization","Proxy-Connection","Accept-Encoding","Accept","User-Agent","Cookie","Expect","Upgrade","TE","Trailer","Keep-Alive"};
    for(auto s:blocked)if(!strcasecmp(n,s))return false;
    return true;
}
bool map_auth_header_value(const char* v){
    if(!v||!*v)return false;for(const unsigned char* p=reinterpret_cast<const unsigned char*>(v);*p;++p)if(*p<32||*p>=127)return false;return true;
}
}
