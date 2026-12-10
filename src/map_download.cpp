#include "map_download.h"
#include "map_online_config.h"
#include "map_pack_manager.h"
#include "map_overlay.h"
#include "map_online_worker.h"
#include "storage_manager.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "memory_manager.h"
#include "task_policy.h"
#include "power_manager.h"
#include "tls_policy.h"
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <algorithm>
namespace maps {
namespace {
constexpr unsigned stack_size=8192;
constexpr char staging[]="/maps/downloads/pending.tmp";
std::atomic<bool> busy{false},pause_requested{false};
std::atomic<DownloadState> state{DownloadState::Idle};
std::atomic<uint32_t> received{0},total{0};
bool suffix(const char* p,const char* ext){size_t a=std::strlen(p),b=std::strlen(ext);return a>=b&&!std::strcmp(p+a-b,ext);}
bool policy(){return !pause_requested.load()&&network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended&&!power_shutting_down();}
bool dirs(const char* p){return SD.exists(p)||SD.mkdir(p);}
bool prepare(const char* destination){
    if(!dirs("/maps")||!dirs(map_data_root)||!dirs("/maps/downloads"))return false;
    char parent[scope_path_capacity];std::snprintf(parent,sizeof(parent),"%s",destination);*std::strrchr(parent,'/')=0;
    for(char* p=parent+std::strlen(map_data_root);*p;++p)if(*p=='/'){*p=0;bool ok=dirs(parent);*p='/';if(!ok)return false;}
    return dirs(parent)&&!SD.exists(destination);
}
#ifndef TWATCH_SIMULATOR
void worker(void* payload){
    auto* req=static_cast<DownloadRequest*>(payload);
    tw_memory::stack_enter(MemoryOwner::Maps,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;
    DownloadState final=DownloadState::Failed;
    uint8_t* buffer=nullptr;
    const uint32_t generation=storage_stats().media_generation;
    auto current=[&](){return policy()&&storage_stats().media_generation==generation&&storage_stats().accepting;};
    do{
        if(!current()||!network_access_url("Maps download",req->url))break;
        {StorageAccess lease;if(!lease||!prepare(req->destination))break;}
        if(wifi_manager_open_temporary(RadioJob::Maps,wifi)!=WifiTemporaryResult::Connected)break;
        if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)break;
        esp_http_client_config_t cfg{};cfg.url=req->url;cfg.timeout_ms=5000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;
        if(!tls_configure_verified(cfg))break;client=esp_http_client_init(&cfg);if(!client)break;
        esp_http_client_set_header(client,"Accept-Encoding","identity");
        if(esp_http_client_open(client,0)!=ESP_OK)break;
        int64_t length=esp_http_client_fetch_headers(client);
        if(esp_http_client_get_status_code(client)!=200||esp_http_client_is_chunked_response(client)||length<=0||length>0x7fffffff)break;
        total.store(uint32_t(length));
        {StorageAccess lease;if(!lease||SD.totalBytes()<SD.usedBytes()||uint64_t(length)>SD.totalBytes()-SD.usedBytes())break;
         if(SD.exists(staging)&&!SD.remove(staging))break;auto file=SD.open(staging,FILE_WRITE);if(!file)break;file.close();}
        buffer=static_cast<uint8_t*>(storage_allocate(4096));if(!buffer)break;
        state.store(DownloadState::Downloading);
        uint32_t count=0;
        while(count<uint32_t(length)&&current()){
            int n=esp_http_client_read(client,reinterpret_cast<char*>(buffer),int(std::min<uint32_t>(4096,uint32_t(length)-count)));if(n<=0||uint32_t(n)>uint32_t(length)-count)break;
            {StorageAccess lease;if(!lease)break;auto file=SD.open(staging,FILE_APPEND);if(!file)break;bool ok=file.write(buffer,n)==size_t(n);file.flush();file.close();if(!ok)break;}
            count+=n;received.store(count);vTaskDelay(1);
        }
        if(count!=uint32_t(length)||!current()||!esp_http_client_is_complete_data_received(client))break;
        state.store(DownloadState::Validating);
        // Use a managed inbox name for format validation; never publish unvalidated data.
        {StorageAccess lease;if(!lease||!current()||!dirs(map_inbox_root))break;
         char candidate[scope_path_capacity];const char* ext=std::strrchr(req->destination,'.');int n=std::snprintf(candidate,sizeof(candidate),"/maps/inbox/download%s",ext);
         if(n<0||size_t(n)>=sizeof(candidate)||SD.exists(candidate)||SD.exists(req->destination)||!SD.rename(staging,candidate))break;
         bool valid=false;
         if(suffix(candidate,".pmtiles")){PackOperation op;std::snprintf(op.source,sizeof(op.source),"%s",candidate);PackOutcome out;valid=manage_pack(op,out)&&out.details.compatible&&out.details.root_valid;}
         else{ // Overlay parser requires a normal library path; validate using format parser below.
             auto file=SD.open(candidate,FILE_READ);size_t len=file?file.size():0;file.close();valid=len>0&&len<=1024*1024;
             if(valid){auto* data=static_cast<char*>(storage_allocate(len+1024));auto* points=static_cast<RoutePoint*>(storage_allocate(route_point_limit*sizeof(RoutePoint)));auto* memory=storage_allocate(sizeof(GpxData));
                 if(!data||!points||!memory)valid=false;else{
                    auto* parsed=new(memory) GpxData{};parsed->points=points;parsed->capacity=route_point_limit;
                    auto f=SD.open(candidate,FILE_READ);valid=f&&f.read(reinterpret_cast<uint8_t*>(data),len)==len;f.close();
                    if(valid){if(suffix(candidate,".geojson"))valid=parse_geojson(data,len,*parsed)==GpxStatus::Ready;else if(suffix(candidate,".kml"))valid=parse_kml(data,len,*parsed)==GpxStatus::Ready;else{
                        struct Reader{const char* p;size_t left;};Reader reader{data,len};
                        valid=parse_gpx([](void* ctx,uint8_t* out,size_t n)->size_t{auto& r=*static_cast<Reader*>(ctx);n=std::min(n,r.left);std::memcpy(out,r.p,n);r.p+=n;r.left-=n;return n;},&reader,*parsed)==GpxStatus::Ready;
                    }}
                 }std::free(data);std::free(points);std::free(memory);
             }
         }
         if(!valid||!current()||!SD.rename(candidate,req->destination)){SD.rename(candidate,staging);break;}
        }
        final=DownloadState::Complete;
    }while(false);
    if(client)esp_http_client_cleanup(client);if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
    std::free(buffer);std::free(req);if(final!=DownloadState::Complete&&pause_requested.load())final=DownloadState::Paused;
    state.store(final);tw_memory::stack_leave(MemoryOwner::Maps,stack_size);busy.store(false);vTaskDelete(nullptr);
}
#endif
}
bool valid_download_request(const DownloadRequest& r){
    if(!std::memchr(r.url,0,sizeof(r.url))||!std::memchr(r.destination,0,sizeof(r.destination))||!valid_https_map_url(r.url)||!map_data_path(r.destination)||!in_folder(r.destination,map_data_root))return false;
    const char* path=r.destination+std::strlen(map_data_root);if(*path!='/'||!std::strchr(path+1,'/'))return false;
    return valid_archive_path(r.destination)||suffix(r.destination,".gpx")||suffix(r.destination,".geojson")||suffix(r.destination,".kml");
}
bool map_download_start(const DownloadRequest& request){
    if(!valid_download_request(request)||busy.load()||!storage_stats().accepting||!network_access_enabled()||!radio_mode_allows(RadioKind::Wifi)||radio_job_busy()||online_session_active())return false;
#ifdef TWATCH_SIMULATOR
    return false;
#else
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered()))return false;
    auto* p=storage_allocate(1024);if(!p)return false;auto* job=new(p) DownloadRequest(request);
    pause_requested.store(false);received.store(0);total.store(0);busy.store(true);state.store(DownloadState::Connecting);
    if(watch_tasks::start_background(worker,"map_download",stack_size,job)!=pdPASS){std::free(job);busy.store(false);state.store(DownloadState::Failed);return false;}return true;
#endif
}
void map_download_pause(){pause_requested.store(true);}
bool map_download_busy(){return busy.load();}
DownloadProgress map_download_progress(){DownloadProgress p;p.state=state.load();p.received=received.load();p.total=total.load();return p;}
}
