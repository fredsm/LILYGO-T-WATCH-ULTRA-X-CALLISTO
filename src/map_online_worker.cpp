#include "map_online_worker.h"
#include "map_png_decoder.h"
#include "network_access.h"
#include "radio_manager.h"
#include "wifi_manager.h"
#include "storage_manager.h"
#include "memory_manager.h"
#include "task_policy.h"
#include <Arduino.h>
#include "tls_policy.h"
#include <atomic>
#include <cstring>
#include <strings.h>
#include <cstdlib>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_timer.h>
#endif
namespace maps {
namespace {
constexpr unsigned stack_bytes=8192;
struct Job {OnlineConfig config;TileKey key;uint32_t revision;bool decode;};
std::atomic<bool> cancelled{false},done{false};
bool pending=false;
OnlineResult result;
bool allowed(){
    return !cancelled.load(std::memory_order_acquire)&&network_access_enabled()&&
        radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;
}
#ifndef TWATCH_SIMULATOR
// Cache only explicit opt-in responses without restrictive Cache-Control.
esp_err_t header_event(esp_http_client_event_t* event){
    if(event->event_id==HTTP_EVENT_ON_HEADER&&event->header_key&&event->header_value){
        if(!strcasecmp(event->header_key,"Cache-Control")||!strcasecmp(event->header_key,"Pragma")||!strcasecmp(event->header_key,"Expires")||!strcasecmp(event->header_key,"Vary")){
            // Conservative initial policy: any explicit cache metadata requires
            // freshness/revalidation support, deferred to a later revision.
            result.cacheable=false;
        }
    }
    return ESP_OK;
}
TileStatus fetch(const Job& job){
    char url[320];if(!online_tile_url(job.config,job.key,url,sizeof(url)))return TileStatus::Invalid;
    if(!allowed())return TileStatus::Cancelled;
    WifiTemporaryLease lease;
    if(wifi_manager_open_temporary(RadioJob::Maps,lease)!=WifiTemporaryResult::Connected)return TileStatus::Retry;
    struct WifiEnd{WifiTemporaryLease& lease;~WifiEnd(){wifi_manager_close_temporary(lease);}} wifi_end{lease};
    if(!allowed()||!network_access_url("Maps",url))return TileStatus::Cancelled;
    if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)return TileStatus::Retry;
    esp_http_client_config_t cfg{};
    result.cacheable=job.config.cache_enabled!=0;
    cfg.event_handler=header_event;
    cfg.url=url;cfg.timeout_ms=3000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;
    if(!tls_configure_verified(cfg))return TileStatus::Retry;
    auto client=esp_http_client_init(&cfg);if(!client)return TileStatus::Retry;
    struct ClientEnd{esp_http_client_handle_t h;~ClientEnd(){esp_http_client_cleanup(h);}} client_end{client};
    if(esp_http_client_set_method(client,HTTP_METHOD_GET)!=ESP_OK||
       esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK||
       esp_http_client_set_header(client,"Accept","image/png")!=ESP_OK||
       esp_http_client_set_header(client,"User-Agent","Callisto-TWatch-Maps/1.0")!=ESP_OK)return TileStatus::Retry;
    const int64_t deadline=esp_timer_get_time()+15000000;
    if(!allowed())return TileStatus::Cancelled;
    if(esp_http_client_open(client,0)!=ESP_OK)return TileStatus::Retry;
    if(!allowed()||esp_timer_get_time()>=deadline)return TileStatus::Cancelled;
    const int64_t length=esp_http_client_fetch_headers(client);
    result.http=esp_http_client_get_status_code(client);
    if(!allowed())return TileStatus::Cancelled;
    auto status=online_http_status(result.http,length);
    if(status!=TileStatus::Ready)return status;
    // Initial provider contract requires a known positive content length.
    // No unbounded chunked response allocation.
    if(esp_http_client_is_chunked_response(client))return TileStatus::Invalid;
    const size_t size=size_t(length);
    auto* buffer=static_cast<uint8_t*>(storage_allocate(size<1024?1024:size));
    if(!buffer)return TileStatus::Retry;
    size_t used=0;
    while(used<size){
        if(!allowed()||esp_timer_get_time()>=deadline){std::free(buffer);return TileStatus::Cancelled;}
        const size_t remaining=size-used;
        const int n=esp_http_client_read(client,reinterpret_cast<char*>(buffer+used),int(remaining<4096?remaining:4096));
        if(n<=0||size_t(n)>remaining){std::free(buffer);return TileStatus::Retry;}
        used+=size_t(n);
    }
    if(!esp_http_client_is_complete_data_received(client)){std::free(buffer);return TileStatus::Invalid;}
    const uint8_t png[]={137,80,78,71,13,10,26,10};
    if(size<45||std::memcmp(buffer,png,sizeof(png))){std::free(buffer);return TileStatus::Invalid;}
    if(!allowed()||esp_timer_get_time()>=deadline){std::free(buffer);return TileStatus::Cancelled;}
    result.data=buffer;result.bytes=size;return TileStatus::Ready;
}
void worker(void* arg){
    tw_memory::stack_enter(MemoryOwner::Maps,stack_bytes);
    auto* job=static_cast<Job*>(arg);
    result.status=fetch(*job);
    if(job->decode&&result.status==TileStatus::Ready){
        result.status=allowed()?decode_png(result.data,result.bytes,result.pixels):TileStatus::Cancelled;
        if(result.status!=TileStatus::Ready||!result.cacheable){std::free(result.data);result.data=nullptr;result.bytes=0;}
    }
    std::free(job);
    tw_memory::stack_leave(MemoryOwner::Maps,stack_bytes);
    done.store(true,std::memory_order_release);
    vTaskDelete(nullptr);
}
#endif
}
TileStatus online_http_status(int code,int64_t length){
    if(code==404||code==410)return TileStatus::Missing;
    if(code==429||code>=500||code<=0)return TileStatus::Retry;
    if(code!=200||length<45||uint64_t(length)>max_png_bytes)return TileStatus::Invalid;
    return TileStatus::Ready;
}
bool online_request(const OnlineConfig& config,TileKey key,uint32_t revision,bool raster_allowed,bool decode){
    if(pending||!online_eligible(config,key,raster_allowed))return false;
    if(!network_access_enabled()||!radio_mode_allows(RadioKind::Wifi)||radio_manager_stats().suspended)return false;
    if(radio_job_busy()||radio_session_active()!=RadioSession::None)return false;
    result=OnlineResult{};result.key=key;result.revision=revision;
    cancelled.store(false,std::memory_order_release);done.store(false,std::memory_order_relaxed);
#ifdef TWATCH_SIMULATOR
    // No real external network traffic in simulator builds.
    result.status=TileStatus::Retry;pending=true;done.store(true,std::memory_order_release);return true;
#else
    if(!tw_memory::optional_stack_ready(stack_bytes,!wifi_manager_powered()))return false;
    auto* mem=storage_allocate(1024);if(!mem)return false;
    auto* job=new(mem) Job{config,key,revision,decode};
    pending=true;
    if(watch_tasks::start_background(worker,"map_https",stack_bytes,job)!=pdPASS){
        pending=false;std::free(job);return false;
    }
    return true;
#endif
}
bool online_poll(OnlineResult& out){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;
    if(!allowed()){
        std::free(result.data);std::free(result.pixels);result.pixels=nullptr;result.data=nullptr;result.bytes=0;result.status=TileStatus::Cancelled;
    }
    out=result;result=OnlineResult{};return true;
}
bool online_pending(){return pending;}
void online_cancel(){cancelled.store(true,std::memory_order_release);}
}
