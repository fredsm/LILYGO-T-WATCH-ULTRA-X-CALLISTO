#include "network_access.h"
#include "addon_fetch.h"
#include "requests.h"
#include "radio_manager.h"
#include <WiFi.h>
#include <algorithm>
#include <cstring>
#ifndef TWATCH_SIMULATOR
#include <esp_http_client.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <sdkconfig.h>
#include <strings.h>
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
extern "C" esp_err_t esp_crt_bundle_attach(void*);
#endif
#endif
namespace twatch::addons {
bool repository_redirect(std::string_view from,std::string_view to){
    auto authority=[](std::string_view url,sdk::Authority& a){
        if(url.size()>2048||url.substr(0,8)!="https://")return false;
        for(unsigned char c:url)if(c<=32||c>=127||c=='#'||c=='\\')return false;
        auto end=url.find_first_of("/?",8);
        return sdk::https_authority(url.substr(0,end),a);
    };
    sdk::Authority a{},b{};
    if(!authority(from,a)||!authority(to,b))return false;
    if(a.port==b.port&&!strcmp(a.host,b.host))return true;
    return a.port==443&&b.port==443&&!strcmp(a.host,"github.com")&&
        (!strcmp(b.host,"release-assets.githubusercontent.com")||!strcmp(b.host,"objects.githubusercontent.com"));
}
Result FirmwareFetch::get(std::string_view source,size_t limit,Bytes& out,const std::atomic<bool>& cancel){
    out.clear();if(!https_url(source)||!limit||limit>max_archive)return Result::Invalid;
    if(cancel.load())return Result::Cancelled;
#ifdef TWATCH_SIMULATOR
    if(!network_access_url("Add-on Manager",std::string(source).c_str()))return Result::InternetBlocked;
    if(source!=url_)return Result::Unavailable;
    if(data_.size()>limit)return Result::Limit;
    out=data_;return Result::Ok;
#else
#if !CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    return Result::Unavailable;
#else
    if(!radio_job_begin(RadioJob::Addon))return Result::Busy;
    struct End {~End(){radio_job_end(RadioJob::Addon);}} end;
    if(WiFi.status()!=WL_CONNECTED)return Result::Unavailable;
    if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<limit+32768)return Result::Limit;
    std::string url(source);
    const int64_t deadline=esp_timer_get_time()+30000000;
    auto stopped=[&]{return cancel.load()||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi));};
    struct Headers{std::string location;bool bad=false;};
    for(unsigned hop=0;hop<=3;++hop){
        if(stopped())return Result::Cancelled;
        if(!network_access_url("Add-on Manager",url.c_str()))return Result::InternetBlocked;
        if(esp_timer_get_time()>=deadline)return Result::Io;
        Headers h;
        esp_http_client_config_t cfg{};
        cfg.url=url.c_str();cfg.timeout_ms=3500;cfg.disable_auto_redirect=true;cfg.buffer_size=1024;
        cfg.crt_bundle_attach=esp_crt_bundle_attach;cfg.user_data=&h;
        cfg.event_handler=[](esp_http_client_event_t* e)->esp_err_t{
            if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Location")){
                auto& h=*static_cast<Headers*>(e->user_data);
                size_t n=strlen(e->header_value);
                if(!h.location.empty()||!n||n>2048)h.bad=true;else h.location.assign(e->header_value,n);
            }return ESP_OK;
        };
        auto client=esp_http_client_init(&cfg);if(!client)return Result::Io;
        struct Cleanup{esp_http_client_handle_t client;~Cleanup(){esp_http_client_cleanup(client);}} cleanup{client};
        esp_http_client_set_header(client,"Accept-Encoding","identity");
        if(esp_http_client_open(client,0)!=ESP_OK)return Result::Io;
        auto length=esp_http_client_fetch_headers(client);
        int status=esp_http_client_get_status_code(client);
        if(stopped())return Result::Cancelled;
        if(status==301||status==302||status==303||status==307||status==308){
            if(h.bad||hop==3||!repository_redirect(url,h.location))return Result::Untrusted;
            url=std::move(h.location);continue;
        }
        bool chunked=esp_http_client_is_chunked_response(client);
        if(status!=200||length<0||(!chunked&&!length))return Result::Io;
        if(length>int64_t(limit))return Result::Limit;
        out.reserve(limit);
        uint8_t chunk[1024];
        while(chunked||out.size()<size_t(length)){
            if(stopped())return Result::Cancelled;
            if(esp_timer_get_time()>=deadline)return Result::Io;
            auto room=std::min(sizeof(chunk),limit+1-out.size());
            int n=esp_http_client_read(client,reinterpret_cast<char*>(chunk),room);
            if(n<=0){if(n==0&&esp_http_client_is_complete_data_received(client))break;return Result::Io;}
            if(size_t(n)>limit-out.size())return Result::Limit;
            out.insert(out.end(),chunk,chunk+n);
        }
        if(stopped())return Result::Cancelled;
        return !out.empty()&&esp_timer_get_time()<deadline&&esp_http_client_is_complete_data_received(client)&&
            (chunked||out.size()==size_t(length))?Result::Ok:Result::Io;
    }
    return Result::Io;
#endif
#endif
}
}
