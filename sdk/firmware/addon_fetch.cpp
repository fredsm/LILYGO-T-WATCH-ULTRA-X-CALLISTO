#include "network_access.h"
#include "addon_fetch.h"
#include "requests.h"
#include "radio_manager.h"
#include "vault_manager.h"
#include "tool_policy.h"
#include "json_reader.h"
#include <WiFi.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
#ifndef TWATCH_SIMULATOR
#include "tls_policy.h"
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <strings.h>
#endif
namespace twatch::addons {
namespace {
constexpr std::string_view github_web="https://github.com/";
constexpr std::string_view github_api="https://api.github.com/repos/";
constexpr std::string_view private_repo="fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO";
bool safe_segment(std::string_view v){
    if(v.empty()||v.size()>100||v=="."||v=="..")return false;
    for(char c:v)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return false;
    return true;
}
bool id_segment(std::string_view s){if(s.empty()||s.size()>20||s[0]=='0')return false;for(char c:s)if(c<'0'||c>'9')return false;return true;}
bool repo_ok(std::string_view repo){
    auto slash=repo.find('/');return slash!=repo.npos&&safe_segment(repo.substr(0,slash))&&safe_segment(repo.substr(slash+1));
}
}
bool github_release_url(std::string_view url,std::string& repo,std::string& tag,std::string& asset){
    if(url.substr(0,github_web.size())!=github_web)return false;
    url.remove_prefix(github_web.size());
    auto split=url.find("/releases/download/");if(split==url.npos)return false;
    auto r=url.substr(0,split);url.remove_prefix(split+19);
    auto slash=url.find('/');if(slash==url.npos||!repo_ok(r)||!safe_segment(url.substr(0,slash))||!safe_segment(url.substr(slash+1)))return false;
    repo=r;tag=url.substr(0,slash);asset=url.substr(slash+1);return true;
}
bool github_authenticated_path(std::string_view url,std::string_view repo){
    if(!repo_ok(repo)||url.substr(0,github_api.size())!=github_api)return false;
    url.remove_prefix(github_api.size());
    if(url.substr(0,repo.size())!=repo)return false;url.remove_prefix(repo.size());
    constexpr std::string_view tags="/releases/tags/",assets="/releases/assets/";
    return (url.substr(0,tags.size())==tags&&safe_segment(url.substr(tags.size())))||
           (url.substr(0,assets.size())==assets&&id_segment(url.substr(assets.size())));
}
bool github_asset_url(std::string_view metadata,std::string_view repo,std::string_view asset,std::string& url){
    url.clear();if(!repo_ok(repo)||!safe_segment(asset)||metadata.size()>128*1024)return false;
    json::Reader reader(metadata);std::string selected;bool seen_assets=false;
    bool ok=reader.members(128,[&](const std::string& key){
        if(key!="assets")return reader.skip();
        if(seen_assets)return false;seen_assets=true;
        return reader.array(0,64,[&]{
            std::string name,id;bool named=false,identified=false;
            if(!reader.members(128,[&](const std::string& field){
                if(field=="name"){if(named)return false;named=true;return reader.str(name,256);}
                if(field=="id"){if(identified)return false;identified=true;return reader.decimal(id,20);}
                return reader.skip();
            }))return false;
            if(name==asset){if(!named||!identified||!id_segment(id)||!selected.empty())return false;selected=std::move(id);}
            return true;
        });
    });
    if(!ok||!reader.done()||selected.empty())return false;
    url=std::string(github_api)+std::string(repo)+"/releases/assets/"+selected;
    return true;
}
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
    return a.port==443&&b.port==443&&(!strcmp(a.host,"github.com")||!strcmp(a.host,"api.github.com"))&&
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
    if(!network_access_url("Add-on Manager",std::string(source).c_str()))return Result::InternetBlocked;
    if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<limit+32768)return Result::Limit;
    std::string repo,tag,asset;
    const bool named=github_release_url(source,repo,tag,asset);
    if(!named&&source.substr(0,github_api.size())==github_api){
        auto rest=source.substr(github_api.size());auto e=rest.find("/releases/assets/");
        if(e!=rest.npos&&github_authenticated_path(source,rest.substr(0,e)))repo=rest.substr(0,e);
    }
    // Explicitly scoped Vault records; never send tokens to arbitrary hosts.
    struct Secret {char value[513]{};~Secret(){encryption::clear(value,sizeof(value));}} token;
    const auto vault_epoch=vault::session_epoch();
    bool auth=false;
    if(!repo.empty()){
        auto rc=vault::get_addon_token(repo.c_str(),token.value);
        auth=rc==vault::Result::Ok;
        if(!auth&&(repo==private_repo||(rc!=vault::Result::Missing&&rc!=vault::Result::Locked)))return Result::Authentication;
    }
    const int64_t deadline=esp_timer_get_time()+30000000;
    auto stopped=[&]{return cancel.load()||(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi))||
        (auth&&(vault::session_epoch()!=vault_epoch||vault::state()==vault::State::Locked||!tool_policy_enabled(vault::addon_download_grant)));};
    struct Headers{std::string location;bool bad=false;};
    auto download=[&](std::string url,size_t cap,Bytes& bytes,bool metadata)->Result{
    bytes.clear();
    for(unsigned hop=0;hop<=3;++hop){
        if(stopped())return Result::Cancelled;
        if(!network_access_url("Add-on Manager",url.c_str()))return Result::InternetBlocked;
        if(esp_timer_get_time()>=deadline)return Result::Io;
        Headers h;
        esp_http_client_config_t cfg{};
        cfg.url=url.c_str();cfg.timeout_ms=3500;cfg.disable_auto_redirect=true;cfg.buffer_size=1024;
        if(!tls_configure_verified(cfg))return Result::Unavailable;cfg.user_data=&h;
        cfg.event_handler=[](esp_http_client_event_t* e)->esp_err_t{
            if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Location")){
                auto& h=*static_cast<Headers*>(e->user_data);
                size_t n=strlen(e->header_value);
                if(!h.location.empty()||!n||n>2048)h.bad=true;else h.location.assign(e->header_value,n);
            }return ESP_OK;
        };
        auto client=esp_http_client_init(&cfg);if(!client)return Result::Io;
        struct Cleanup{esp_http_client_handle_t client;~Cleanup(){esp_http_client_cleanup(client);}} cleanup{client};
        if(esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK)return Result::Io;
        bool authenticated=auth&&hop==0&&github_authenticated_path(url,repo);
        if(authenticated){
            char header[520]{};
            snprintf(header,sizeof(header),"Bearer %s",token.value);
            bool ok=esp_http_client_set_header(client,"Authorization",header)==ESP_OK;
            encryption::clear(header,sizeof(header));
            if(!ok||esp_http_client_set_header(client,"User-Agent","TWatch-CALLISTO")!=ESP_OK||
                esp_http_client_set_header(client,"Accept",metadata?"application/vnd.github+json":"application/octet-stream")!=ESP_OK||
                esp_http_client_set_header(client,"X-GitHub-Api-Version","2022-11-28")!=ESP_OK)return Result::Io;
        }
        if(stopped())return Result::Cancelled;
        if(esp_http_client_open(client,0)!=ESP_OK)return Result::Io;
        auto length=esp_http_client_fetch_headers(client);
        int status=esp_http_client_get_status_code(client);
        if(stopped())return Result::Cancelled;
        if(status==301||status==302||status==303||status==307||status==308){
            if(h.bad||hop==3||metadata||!repository_redirect(url,h.location))return Result::Untrusted;
            url=std::move(h.location);continue;
        }
        bool chunked=esp_http_client_is_chunked_response(client);
        if(status==401||status==403||(auth&&status==404))return Result::Authentication;
        if(status!=200||length<0||(!chunked&&!length))return Result::Io;
        if(length>int64_t(cap))return Result::Limit;
        bytes.reserve(cap);
        uint8_t chunk[1024];
        while(chunked||bytes.size()<size_t(length)){
            if(stopped())return Result::Cancelled;
            if(esp_timer_get_time()>=deadline)return Result::Io;
            auto room=std::min(sizeof(chunk),cap+1-bytes.size());
            int n=esp_http_client_read(client,reinterpret_cast<char*>(chunk),room);
            if(n<=0){if(n==0&&esp_http_client_is_complete_data_received(client))break;return Result::Io;}
            if(size_t(n)>cap-bytes.size())return Result::Limit;
            bytes.insert(bytes.end(),chunk,chunk+n);
        }
        if(stopped())return Result::Cancelled;
        return !bytes.empty()&&esp_timer_get_time()<deadline&&esp_http_client_is_complete_data_received(client)&&
            (chunked||bytes.size()==size_t(length))?Result::Ok:Result::Io;
    }
    return Result::Io;
    };
    std::string url(source);
    if(auth&&named){
        Bytes metadata;
        constexpr size_t metadata_limit=128*1024;
        if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<metadata_limit+32768)return Result::Limit;
        auto result=download(std::string(github_api)+repo+"/releases/tags/"+tag,metadata_limit,metadata,true);
        if(result!=Result::Ok)return result;
        if(!github_asset_url({reinterpret_cast<const char*>(metadata.data()),metadata.size()},repo,asset,url))return Result::NotFound;
    }
    if(stopped())return Result::Cancelled;
    return download(std::move(url),limit,out,false);
#endif
#endif
}
}
