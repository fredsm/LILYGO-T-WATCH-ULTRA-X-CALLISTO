#include "network_access.h"
#include "io_backend.h"
#include "internal_flash_gate.h"
#include "radio_manager.h"
#include "vault_manager.h"
#include <FFat.h>
#include <WiFi.h>
#include <cstring>
#include <cstdio>
#include <string>
#include <memory>
#include <new>
#include <algorithm>
#ifndef TWATCH_SIMULATOR
#include "tls_policy.h"
#include <esp_timer.h>
#endif
namespace twatch::sdk {
namespace {
tw_request_result result(tw_status s){tw_request_result r{};r.status=s;return r;}
bool remove_if(const std::string& p){return !FFat.exists(p.c_str())||FFat.remove(p.c_str());}
bool dir(const std::string& p){
    if(!FFat.exists(p.c_str()))return FFat.mkdir(p.c_str());
#ifdef TWATCH_SIMULATOR
    return sim_ffat_dirs.count(p)!=0;
#else
    auto f=FFat.open(p.c_str(),FILE_READ);return f&&f.isDirectory();
#endif
}
bool bounded(const char* s,size_t max,size_t& n){
    n=0;while(n<=max&&s[n])++n;return n<=max;
}
bool valid_identity(const tw_identity& id){
    size_t p,t;if(!bounded(id.package_id,TW_PACKAGE_ID_MAX,p)||!bounded(id.tool_id,TW_TOOL_ID_MAX,t))return false;
    // Same canonical grammar as dispatcher; no path strings from add-on code.
    OwnerRegistry check;tw_owner ignored{};
    return check.activate({id.package_id,p},{id.tool_id,t},0,0,ignored)==TW_OK;
}
uint16_t little(const uint8_t* b){return uint16_t(b[0])|uint16_t(b[1])<<8;}
void little(uint8_t* b,uint16_t n){b[0]=uint8_t(n);b[1]=uint8_t(n>>8);}
constexpr uint8_t magic[]={'T','W','S','1'};
struct Record {unsigned start=0,end=0,data=0,size=0;};
bool parse(const uint8_t* b,unsigned n,std::string_view target,Record& found,unsigned& count){
    count=0;found={};
    if(n<sizeof(magic)||memcmp(b,magic,sizeof(magic)))return false;
    for(unsigned pos=sizeof(magic);pos<n;){
        if(n-pos<4||++count>FirmwareIo::store_records)return false;
        const auto path=unsigned(little(b+pos)),size=unsigned(little(b+pos+2));
        if(!path||path>TW_PATH_MAX||size>TW_PAYLOAD_MAX||n-pos-4<path+size)return false;
        std::string_view name(reinterpret_cast<const char*>(b+pos+4),path);
        if(!private_path(name))return false;
        // Reject corrupt duplicate keys, bounded by the record limit.
        for(unsigned prev=sizeof(magic);prev<pos;){
            unsigned len=little(b+prev);
            if(name==std::string_view(reinterpret_cast<const char*>(b+prev+4),len))return false;
            prev+=4+len+little(b+prev+2);
        }
        if(name==target)found={pos,pos+4+path+size,pos+4+path,size};
        pos+=4+path+size;
    }return true;
}
bool read(const std::string& path,uint8_t* bytes,unsigned& n){
    auto f=FFat.open(path.c_str(),FILE_READ);if(!f||f.size()>FirmwareIo::store_bytes)return false;
    n=unsigned(f.size());bool ok=f.read(bytes,n)==n;f.close();return ok;
}
bool stage(const std::string& path,const uint8_t* b,unsigned n){
    if(!remove_if(path))return false;
    auto f=FFat.open(path.c_str(),FILE_WRITE);if(!f)return false;
    bool ok=f.write(b,n)==n;f.flush();f.close();if(!ok)return false;
    f=FFat.open(path.c_str(),FILE_READ);if(!f||f.size()!=n)return false;
    uint8_t chunk[128];
    for(unsigned i=0;i<n;){auto len=std::min(unsigned(sizeof(chunk)),n-i);
        if(f.read(chunk,len)!=len||memcmp(chunk,b+i,len))return false;i+=len;
    }return true;
}
}
tw_request_result FirmwareIo::execute(const RequestJob& j,const std::atomic<bool>& cancel){
    if(cancel.load())return result(TW_CANCELLED);
    if(!valid_identity(j.identity)||!j.spec.target_length||j.spec.target_length>TW_URL_MAX||
       j.spec.target[j.spec.target_length]||j.spec.body.length>TW_PAYLOAD_MAX)return result(TW_INVALID);
    if(j.spec.flags&~TW_REQUEST_BACKGROUND)return result(TW_INVALID);
    if(j.spec.kind!=TW_NETWORK_HTTPS&&j.headers.length)return result(TW_INVALID);
    if((j.spec.flags&TW_REQUEST_BACKGROUND)&&!(j.identity.granted&TW_PERM_BACKGROUND))return result(TW_DENIED);
    if(j.spec.kind==TW_NETWORK_HTTPS){
        if(!(j.identity.granted&TW_PERM_NETWORK_HTTPS))return result(TW_DENIED);
        return https(j,cancel);
    }
    if(!(j.identity.granted&TW_PERM_STORAGE_PRIVATE))return result(TW_DENIED);
    return storage(j,cancel);
}
tw_request_result FirmwareIo::storage(const RequestJob& j,const std::atomic<bool>& cancel){
    const auto& s=j.spec;std::string_view key(s.target,s.target_length);
    if(!private_path(key)||s.kind<TW_STORAGE_READ||s.kind>TW_STORAGE_REMOVE||
       s.read_limit>TW_PAYLOAD_MAX||s.method||
       (s.kind==TW_STORAGE_READ?(!s.read_limit||s.body.length):(s.offset||s.read_limit||(s.kind==TW_STORAGE_REMOVE&&s.body.length))))return result(TW_INVALID);
    InternalFlashLease lease;if(!lease)return result(TW_BUSY);
    if(!FFat.begin(false,"/fs"))return result(TW_UNAVAILABLE);
    // Key names live inside the file, not in the FAT namespace. Identity-only
    // root avoids traversal, case aliases, reserved temp names and huge trees.
    std::string base="/AddonData", pkg=base+"/"+j.identity.package_id;
    if(!dir(base)||!dir(pkg))return result(TW_IO_ERROR);
    auto prefix=pkg+"/"+j.identity.tool_id;
    auto primary=prefix+".dat",backup=prefix+".bak",temp=prefix+".tmp";
    auto bytes=std::unique_ptr<uint8_t[]>(new(std::nothrow) uint8_t[store_bytes]);
    if(!bytes)return result(TW_UNAVAILABLE);
    unsigned n=sizeof(magic),count=0;Record found{};
    memcpy(bytes.get(),magic,n);
    bool have=FFat.exists(primary.c_str()),have_backup=FFat.exists(backup.c_str());
    bool good=have&&read(primary,bytes.get(),n)&&parse(bytes.get(),n,key,found,count);
    if(!good&&have_backup){
        good=read(backup,bytes.get(),n)&&parse(bytes.get(),n,key,found,count);
        if(good){
            if(!remove_if(primary)||!FFat.rename(backup.c_str(),primary.c_str()))return result(TW_IO_ERROR);
            have=true;
        }
    }
    if(!good&&(have||have_backup))return result(TW_IO_ERROR); // never overwrite corrupt store
    if(cancel.load())return result(TW_CANCELLED);
    if(s.kind==TW_STORAGE_READ){
        if(!found.start)return result(TW_NOT_FOUND);
        if(s.offset>found.size)return result(TW_INVALID);
        auto r=result(TW_OK);r.body.length=uint16_t(std::min(unsigned(s.read_limit),found.size-s.offset));
        memcpy(r.body.bytes,bytes.get()+found.data+s.offset,r.body.length);r.detail=int32_t(found.size);return r;
    }
    if(s.kind==TW_STORAGE_REMOVE&&!found.start)return result(TW_NOT_FOUND);
    if(found.start){
        memmove(bytes.get()+found.start,bytes.get()+found.end,n-found.end);
        n-=found.end-found.start;--count;
    }
    if(s.kind==TW_STORAGE_REPLACE){
        unsigned added=4+s.target_length+s.body.length;
        if(count>=store_records||added>store_bytes-n)return result(TW_LIMIT);
        little(bytes.get()+n,s.target_length);little(bytes.get()+n+2,s.body.length);
        memcpy(bytes.get()+n+4,s.target,s.target_length);
        memcpy(bytes.get()+n+4+s.target_length,s.body.bytes,s.body.length);n+=added;
    }
    if(!stage(temp,bytes.get(),n))return result(TW_IO_ERROR);
    if(cancel.load()){remove_if(temp);return result(TW_CANCELLED);}
    // Once commit begins, finish or recover before worker ACK. Never delete
    // the only good copy. No storage mutation occurs after that ACK.
    if(have&&(!remove_if(backup)||!FFat.rename(primary.c_str(),backup.c_str())))return result(TW_IO_ERROR);
    if(!FFat.rename(temp.c_str(),primary.c_str())){
        if(have&&!FFat.exists(primary.c_str()))FFat.rename(backup.c_str(),primary.c_str());
        return result(TW_IO_ERROR);
    }
    remove_if(backup);return result(TW_OK);
}
tw_request_result FirmwareIo::https(const RequestJob& j,const std::atomic<bool>& cancel){
    const auto& s=j.spec;Authority a{};
    if(!https_authority({s.target,s.target_length},a)||s.method<TW_HTTP_GET||s.method>TW_HTTP_DELETE||!s.read_limit||s.read_limit>TW_PAYLOAD_MAX||s.offset||(s.method==TW_HTTP_GET&&s.body.length))return result(TW_INVALID);
    std::array<HttpHeader,TW_HTTP_HEADER_COUNT> headers{};size_t header_count=0;
    if(!http_headers_parse(j.headers,headers,header_count))return result(TW_INVALID);
    if(!policy_||!policy_(j.identity,a))return result(TW_DENIED);
    if(cancel.load())return result(TW_CANCELLED);
    char tool[64];snprintf(tool,sizeof(tool),"%s/%s",j.identity.package_id,j.identity.tool_id);
#ifdef TWATCH_SIMULATOR
    if(!network_access_url(tool,s.target))return result(TW_DENIED);
    // No live networking in the simulator. Test transport with explicit fixtures.
    return result(TW_UNAVAILABLE);
#else
#if !CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    return result(TW_UNAVAILABLE);
#else
    if(!radio_job_begin(RadioJob::Addon))return result(TW_BUSY);
    struct End {~End(){radio_job_end(RadioJob::Addon);}} end;
    if(WiFi.status()!=WL_CONNECTED)return result(TW_UNAVAILABLE);
    if(!network_access_url(tool,s.target))return result(TW_DENIED);
    esp_http_client_config_t cfg{};
    cfg.url=s.target;cfg.timeout_ms=3000;cfg.disable_auto_redirect=true;cfg.buffer_size=1024;
    if(!tls_configure_verified(cfg))return result(TW_UNAVAILABLE);
    auto client=esp_http_client_init(&cfg);if(!client)return result(TW_IO_ERROR);
    struct Cleanup {esp_http_client_handle_t h;~Cleanup(){esp_http_client_cleanup(h);}} cleanup{client};
    const esp_http_client_method_t methods[]={HTTP_METHOD_GET,HTTP_METHOD_POST,HTTP_METHOD_PUT,HTTP_METHOD_PATCH,HTTP_METHOD_DELETE};
    if(esp_http_client_set_method(client,methods[s.method-1])!=ESP_OK)return result(TW_IO_ERROR);
    if(esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK)return result(TW_IO_ERROR);
    if(s.body.length&&esp_http_client_set_header(client,"Content-Type","application/json")!=ESP_OK)return result(TW_IO_ERROR);
    // Resolve secrets only inside the firmware transport after endpoint
    // authorization. Never return Vault values to Lua/native dispatch.
    char origin[272];
    if(a.port==443)snprintf(origin,sizeof(origin),"https://%s",a.host);
    else snprintf(origin,sizeof(origin),"https://%s:%u",a.host,unsigned(a.port));
    bool uses_vault=false;const auto vault_epoch=vault::session_epoch();
    for(size_t i=0;i<header_count;++i){
        const auto& h=headers[i];
        struct Secret {char value[513]{};~Secret(){encryption::clear(value,sizeof(value));}} secret;
        const char* value=h.value;
        if(h.source==TW_HTTP_HEADER_VAULT){
            uses_vault=true;
            if(vault::get_http_header(j.identity.package_id,j.identity.tool_id,origin,h.name,h.value,secret.value)!=vault::Result::Ok)
                return result(TW_DENIED);
            value=secret.value;
            if(!valid_http_header_value(value))return result(TW_INVALID);
        }
        if(esp_http_client_set_header(client,h.name,value)!=ESP_OK)return result(TW_IO_ERROR);
    }
    const int64_t deadline=esp_timer_get_time()+15000000;
    auto gate=[&](){return cancel.load()||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi));};
    if(gate())return result(TW_CANCELLED);
    if(uses_vault&&(vault::session_epoch()!=vault_epoch||vault::state()==vault::State::Locked))return result(TW_DENIED);
    if(!network_access_enabled()&&!network_access_url(tool,s.target))return result(TW_DENIED);
    if(esp_http_client_open(client,s.body.length)!=ESP_OK)return result(TW_IO_ERROR);
    for(unsigned pos=0;pos<s.body.length;){
        if(gate())return result(TW_CANCELLED);
        if(esp_timer_get_time()>=deadline)return result(TW_IO_ERROR);
        int written=esp_http_client_write(client,reinterpret_cast<const char*>(s.body.bytes+pos),s.body.length-pos);
        if(written<=0)return result(TW_IO_ERROR);pos+=unsigned(written);
    }
    const auto length=esp_http_client_fetch_headers(client);
    bool chunked=esp_http_client_is_chunked_response(client);
    auto r=result(TW_OK);r.detail=esp_http_client_get_status_code(client);
    if(gate())return result(TW_CANCELLED);
    if(r.detail<100||r.detail>599||length<0)return result(TW_IO_ERROR);
    if(length>s.read_limit)return result(TW_LIMIT);
    // Reject redirects, even when they point to an approved host.
    if(r.detail>=300&&r.detail<400)return result(TW_DENIED);
    uint8_t chunk[128];unsigned n=0;
    while(chunked || n<unsigned(length)){
        if(gate())return result(TW_CANCELLED);
        if(esp_timer_get_time()>=deadline)return result(TW_IO_ERROR);
        auto room=std::min(unsigned(sizeof(chunk)),unsigned(s.read_limit)+1-n);
        int got=esp_http_client_read(client,reinterpret_cast<char*>(chunk),room);
        if(got<=0){if(got==0&&esp_http_client_is_complete_data_received(client))break;return result(TW_IO_ERROR);}
        if(n+unsigned(got)>s.read_limit)return result(TW_LIMIT);
        memcpy(r.body.bytes+n,chunk,got);n+=unsigned(got);
        if(esp_http_client_is_complete_data_received(client)&&(!chunked&&n==unsigned(length)))break;
    }
    if(gate())return result(TW_CANCELLED);
    if(esp_timer_get_time()>=deadline||!esp_http_client_is_complete_data_received(client)||(!chunked&&n!=unsigned(length)))return result(TW_IO_ERROR);
    r.body.length=uint16_t(n);return r;
#endif
#endif
}
}
