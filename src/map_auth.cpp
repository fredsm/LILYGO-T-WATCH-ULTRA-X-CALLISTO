#include "map_auth.h"
#include "vault_manager.h"
#include "storage_manager.h"
#include "encryption_manager.h"
#include <cstdlib>
#include <new>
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
bool map_auth_current(const MapAuth& auth,uint32_t epoch){return !map_auth_active(auth)||(vault::state()!=vault::State::Locked&&vault::session_epoch()==epoch);}
#ifndef TWATCH_SIMULATOR
bool map_auth_apply(esp_http_client_handle_t client,const MapAuth& auth,const char* url,uint32_t& epoch){return map_auth_apply_for(client,auth,url,epoch,ToolId::Map,"maps");}
bool map_auth_apply_for(esp_http_client_handle_t client,const MapAuth& auth,const char* url,uint32_t& epoch,ToolId caller,const char* user){
    epoch=vault::session_epoch();if(!valid_map_auth(auth)||!client)return false;if(!map_auth_active(auth))return true;
    char origin[129];if(!map_auth_origin(url,origin,sizeof(origin)))return false;
    auto* memory=storage_allocate(sizeof(vault::Record));if(!memory)return false;auto* record=new(memory) vault::Record{};
    struct Cleanup{vault::Record* record;~Cleanup(){encryption::clear(record,sizeof(*record));std::free(record);}} cleanup{record};
    if(vault::get(caller,auth.reference,*record)!=vault::Result::Ok||!map_auth_current(auth,epoch))return false;
    if(!std::memchr(record->user,0,sizeof(record->user))||!std::memchr(record->detail,0,sizeof(record->detail))||record->kind!=vault::Kind::Api||std::strcmp(record->user,user)||std::strcmp(record->detail,origin))return false;
    bool any=false;
    if(record->secret[0]){
        if(!std::memchr(record->secret,0,sizeof(record->secret))||!map_auth_header_value(record->secret)||
           (std::strncmp(record->secret,"Bearer ",7)&&std::strncmp(record->secret,"Basic ",6)))return false;
        any=true;
    }
    // Validate everything before applying headers. Authorization may be supplied
    // as a custom field only if the dedicated field is empty.
    for(unsigned i=0;i<3;++i){
        const auto& field=record->fields[i];
        if(!std::memchr(field.name,0,sizeof(field.name))||!std::memchr(field.value,0,sizeof(field.value)))return false;
        if(!field.name[0]&&!field.value[0])continue;
        if(!map_auth_header_name(field.name)||!map_auth_header_value(field.value))return false;
        if(record->secret[0]&&!strcasecmp(field.name,"Authorization"))return false;
        for(unsigned j=0;j<i;++j)if(!strcasecmp(field.name,record->fields[j].name))return false;
        any=true;
    }
    if(!any||!map_auth_current(auth,epoch))return false;
    if(record->secret[0]&&esp_http_client_set_header(client,"Authorization",record->secret)!=ESP_OK)return false;
    for(const auto& field:record->fields)if(field.name[0]&&esp_http_client_set_header(client,field.name,field.value)!=ESP_OK)return false;
    return map_auth_current(auth,epoch);
}
#endif
}
