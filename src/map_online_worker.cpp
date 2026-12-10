#include "map_online_worker.h"
#include "map_png_decoder.h"
#include "map_online_cache.h"
#include "vault_manager.h"
#include <SD.h>
#include "map_remote_archive.h"
#include "map_vector_renderer.h"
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
#include <algorithm>
#include "power_manager.h"
#ifndef TWATCH_SIMULATOR
#include <esp_timer.h>
#endif
namespace maps {
namespace {
constexpr unsigned stack_bytes=8192;
struct Job {OnlineConfig config;TileKey key;uint32_t revision;bool decode;uint16_t* base;};
std::atomic<bool> cancelled{false},done{false};
bool pending=false;
std::atomic<bool> session_running{false},session_stop{false};
std::atomic<Job*> queued{nullptr};
std::atomic_flag admission=ATOMIC_FLAG_INIT;

OnlineResult result;
// UI publishes once before worker admission; unchanged until result drained.
uint32_t requested_vault_epoch=0;bool requested_auth=false;
TileEncoding result_encoding=TileEncoding::PNG;
bool policy_allowed(){
    return network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;
}
bool allowed(){
    return !cancelled.load(std::memory_order_acquire)&&!session_stop.load(std::memory_order_acquire)&&policy_allowed();
}
#ifndef TWATCH_SIMULATOR
struct RangeHeaders {char range[96]{},etag[128]{};bool bad_encoding=false;};
RangeHeaders* range_headers=nullptr;
CacheFreshness freshness;
// Cache only explicit opt-in responses without restrictive Cache-Control.
esp_err_t header_event(esp_http_client_event_t* event){
    if(event->event_id==HTTP_EVENT_ON_HEADER&&event->header_key&&event->header_value){
        if(range_headers){
            if(!strcasecmp(event->header_key,"Content-Range")){if(std::strlen(event->header_value)<sizeof(range_headers->range))std::snprintf(range_headers->range,sizeof(range_headers->range),"%s",event->header_value);}
            if(!strcasecmp(event->header_key,"ETag")){if(std::strlen(event->header_value)<sizeof(range_headers->etag))std::snprintf(range_headers->etag,sizeof(range_headers->etag),"%s",event->header_value);}
            if(!strcasecmp(event->header_key,"Content-Encoding")&&strcasecmp(event->header_value,"identity"))range_headers->bad_encoding=true;
        }
        cache_control(freshness,event->header_key,event->header_value);
    }
    return ESP_OK;
}
// One worker owns this bounded cache. The first range is always fetched
// from origin to establish the current strong ETag before using any cached bytes.
struct RangeContext {esp_http_client_handle_t client;int64_t deadline;const OnlineConfig* config;uint32_t auth_epoch;char etag[128]{};uint64_t total=0;};
struct RangeRecord {uint32_t magic=0x524e4731,stored=0,ttl=0,checksum=0;uint64_t offset=0,total=0;uint32_t length=0;char url[256]{},etag[128]{};};
constexpr unsigned range_slots=64;
constexpr size_t range_memory_limit=512*1024;
struct MemoryRange {RangeRecord record;uint8_t* data=nullptr;};
MemoryRange* memory_range=nullptr;
uint32_t range_hash(uint32_t h,const void* data,size_t n){auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
void range_path(const RangeContext& c,uint64_t offset,size_t length,char* out,size_t cap){auto h=range_hash(2166136261u,c.config->url,std::strlen(c.config->url));h=range_hash(h,&offset,sizeof(offset));h=range_hash(h,&length,sizeof(length));std::snprintf(out,cap,"/map-cache/r%02u.bin",unsigned(h%range_slots));}
bool range_matches(const RangeRecord& h,const RangeContext& c,uint64_t offset,size_t length){return h.magic==0x524e4731&&h.offset==offset&&h.length==length&&h.total==c.total&&std::memchr(h.url,0,sizeof(h.url))&&std::memchr(h.etag,0,sizeof(h.etag))&&!std::strcmp(h.url,c.config->url)&&!std::strcmp(h.etag,c.etag)&&cache_fresh(h.stored,h.ttl,cache_epoch_now());}
void drop_range_memory(){if(memory_range){std::free(memory_range->data);std::free(memory_range);memory_range=nullptr;}}
bool read_cached_range(const RangeContext& c,uint64_t offset,size_t length,uint8_t*& data){
    if(map_auth_active(c.config->auth)||!c.config->cache_enabled||!c.etag[0]||!offset)return false;
    if(memory_range&&range_matches(memory_range->record,c,offset,length)){data=static_cast<uint8_t*>(storage_allocate(length<1024?1024:length));if(data){std::memcpy(data,memory_range->data,length);return true;}}
    StorageAccess lease;if(!lease)return false;char path[48];range_path(c,offset,length,path,sizeof(path));auto file=SD.open(path,FILE_READ);if(!file)return false;
    RangeRecord h;bool ok=file.size()==sizeof(h)+length&&file.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&range_matches(h,c,offset,length);
    if(ok){data=static_cast<uint8_t*>(storage_allocate(length<1024?1024:length));ok=data&&file.read(data,length)==length&&range_hash(2166136261u,data,length)==h.checksum;}
    file.close();if(!ok){std::free(data);data=nullptr;}return ok;
}
void store_cached_range(const RangeContext& c,uint64_t offset,size_t length,const uint8_t* data,uint32_t ttl){
    if(map_auth_active(c.config->auth)||!c.config->cache_enabled||!ttl||!offset||!data)return;RangeRecord h;h.stored=cache_epoch_now();h.ttl=ttl;if(!h.stored)return;
    h.offset=offset;h.total=c.total;h.length=length;h.checksum=range_hash(2166136261u,data,length);std::snprintf(h.url,sizeof(h.url),"%s",c.config->url);std::snprintf(h.etag,sizeof(h.etag),"%s",c.etag);
    drop_range_memory();if(length<=range_memory_limit){auto* mem=storage_allocate(1024);if(mem){memory_range=new(mem) MemoryRange{};memory_range->data=static_cast<uint8_t*>(storage_allocate(length<1024?1024:length));if(memory_range->data){memory_range->record=h;std::memcpy(memory_range->data,data,length);}else drop_range_memory();}}
    StorageAccess lease;if(!lease)return;if(!SD.exists("/map-cache")&&!SD.mkdir("/map-cache"))return;
    char path[48];range_path(c,offset,length,path,sizeof(path));const char* tmp="/map-cache/range.tmp";if(SD.exists(tmp)&&!SD.remove(tmp))return;
    auto file=SD.open(tmp,FILE_WRITE);if(!file)return;bool ok=file.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h);
    for(size_t at=0;ok&&at<length;){size_t n=std::min<size_t>(4096,length-at);ok=file.write(data+at,n)==n;at+=n;}file.flush();file.close();
    if(ok&&(!SD.exists(path)||SD.remove(path)))ok=SD.rename(tmp,path);else ok=false;if(!ok)SD.remove(tmp);
}
TileStatus range_read(void* ptr,uint64_t offset,size_t length,uint8_t*& data,uint64_t& total){
    auto& c=*static_cast<RangeContext*>(ptr);data=nullptr;total=0;
    if(!allowed()||!map_auth_current(c.config->auth,c.auth_epoch)||esp_timer_get_time()>=c.deadline)return TileStatus::Cancelled;
    if(!length||length>max_png_bytes||offset>UINT64_MAX-(length-1))return TileStatus::Invalid;
    if(read_cached_range(c,offset,length,data)){total=c.total;return TileStatus::Ready;}
    freshness=CacheFreshness{};
    char value[96];std::snprintf(value,sizeof(value),"bytes=%llu-%llu",(unsigned long long)offset,(unsigned long long)(offset+length-1));
    if(esp_http_client_set_header(c.client,"Range",value)!=ESP_OK)return TileStatus::Retry;
    if(c.etag[0]&&esp_http_client_set_header(c.client,"If-Match",c.etag)!=ESP_OK)return TileStatus::Retry;
    RangeHeaders headers;range_headers=&headers;
    struct Cleanup{esp_http_client_handle_t client;~Cleanup(){range_headers=nullptr;esp_http_client_close(client);}} cleanup{c.client};
    if(esp_http_client_open(c.client,0)!=ESP_OK)return TileStatus::Retry;
    int64_t n=esp_http_client_fetch_headers(c.client);result.http=esp_http_client_get_status_code(c.client);
    if(result.http==429||result.http>=500)return TileStatus::Retry;
    if(result.http==404||result.http==410)return TileStatus::Missing;
    // Reject 200 before reading any body. Never download an entire archive here.
    if(result.http!=206||n!=int64_t(length)||headers.bad_encoding||esp_http_client_is_chunked_response(c.client)||!parse_map_content_range(headers.range,offset,length,total))return TileStatus::Invalid;
    size_t taglen=std::strlen(headers.etag);if(taglen<2||headers.etag[0]!='"'||headers.etag[taglen-1]!='"')return TileStatus::Invalid;
    if(c.etag[0]&&(std::strcmp(c.etag,headers.etag)||c.total!=total))return TileStatus::Invalid;
    std::snprintf(c.etag,sizeof(c.etag),"%s",headers.etag);c.total=total;
    auto* buf=static_cast<uint8_t*>(storage_allocate(length<1024?1024:length));if(!buf)return TileStatus::Retry;
    size_t used=0;while(used<length){
        if(!allowed()||!map_auth_current(c.config->auth,c.auth_epoch)||esp_timer_get_time()>=c.deadline){std::free(buf);return TileStatus::Cancelled;}
        int got=esp_http_client_read(c.client,reinterpret_cast<char*>(buf+used),int(std::min<size_t>(4096,length-used)));
        if(got<=0||size_t(got)>length-used){std::free(buf);return TileStatus::Retry;}used+=got;
    }
    if(!map_auth_current(c.config->auth,c.auth_epoch)){std::free(buf);return TileStatus::Cancelled;}
    if(!esp_http_client_is_complete_data_received(c.client)){std::free(buf);return TileStatus::Invalid;}data=buf;store_cached_range(c,offset,length,buf,cache_remaining(freshness));return TileStatus::Ready;
}
TileStatus fetch(const Job& job,esp_http_client_handle_t& client){
    char url[320];if(!online_tile_url(job.config,job.key,url,sizeof(url)))return TileStatus::Invalid;
    if(!allowed())return TileStatus::Cancelled;
    if(!allowed()||!network_access_url("Maps",url))return TileStatus::Cancelled;
    if(!client&&(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024))return TileStatus::Retry;
    esp_http_client_config_t cfg{};
    freshness=CacheFreshness{};
    result.cacheable=!map_auth_active(job.config.auth)&&job.config.cache_enabled!=0&&job.config.type!=OnlineType::PMTiles;
    result_encoding=job.config.type==OnlineType::MVT?TileEncoding::MVT:TileEncoding::PNG;
    cfg.event_handler=header_event;
    cfg.url=url;cfg.timeout_ms=3000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;
    if(!tls_configure_verified(cfg))return TileStatus::Retry;
    // Never reuse a client across authenticated requests or origins.
    if(client){esp_http_client_cleanup(client);client=nullptr;}
    client=esp_http_client_init(&cfg);
    if(!client)return TileStatus::Retry;
    if(esp_http_client_set_method(client,HTTP_METHOD_GET)!=ESP_OK||
       esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK||
       esp_http_client_set_header(client,"Accept",job.config.type==OnlineType::PNG?"image/png":"application/octet-stream")!=ESP_OK||
       esp_http_client_set_header(client,"User-Agent","Callisto-TWatch-Maps/1.0")!=ESP_OK)return TileStatus::Retry;
    uint32_t auth_epoch=0;if(!map_auth_apply(client,job.config.auth,url,auth_epoch))return TileStatus::Cancelled;
    const int64_t deadline=esp_timer_get_time()+15000000;
    if(job.config.type==OnlineType::PMTiles){
        esp_http_client_delete_header(client,"If-Match");
        RangeContext ctx{client,deadline,&job.config,auth_epoch};auto st=remote_archive_tile(range_read,&ctx,job.key,result.data,result.bytes,result_encoding);
        esp_http_client_cleanup(client);client=nullptr;
        if(st==TileStatus::Ready&&((job.config.role==SourceRole::RasterOverlay&&result_encoding!=TileEncoding::PNG)||(job.config.role==SourceRole::VectorOverlay&&result_encoding!=TileEncoding::MVT))){std::free(result.data);result.data=nullptr;result.bytes=0;return TileStatus::Invalid;}return st;
    }
    esp_http_client_delete_header(client,"Range");esp_http_client_delete_header(client,"If-Match");
    if(!allowed()||!map_auth_current(job.config.auth,auth_epoch))return TileStatus::Cancelled;
    if(esp_http_client_open(client,0)!=ESP_OK)return TileStatus::Retry;
    if(!allowed()||!map_auth_current(job.config.auth,auth_epoch)||esp_timer_get_time()>=deadline)return TileStatus::Cancelled;
    const int64_t length=esp_http_client_fetch_headers(client);
    result.http=esp_http_client_get_status_code(client);
    if(!allowed())return TileStatus::Cancelled;
    auto status=job.config.type==OnlineType::MVT&&result.http==200&&length>0&&uint64_t(length)<=max_png_bytes?TileStatus::Ready:online_http_status(result.http,length);
    if(status!=TileStatus::Ready)return status;
    // Initial provider contract requires a known positive content length.
    // No unbounded chunked response allocation.
    if(esp_http_client_is_chunked_response(client))return TileStatus::Invalid;
    result.cache_ttl=cache_remaining(freshness);result.cache_stored=cache_epoch_now();result.cacheable=result.cacheable&&result.cache_ttl&&result.cache_stored;
    const size_t size=size_t(length);
    auto* buffer=static_cast<uint8_t*>(storage_allocate(size<1024?1024:size));
    if(!buffer)return TileStatus::Retry;
    size_t used=0;
    while(used<size){
        if(!allowed()||!map_auth_current(job.config.auth,auth_epoch)||esp_timer_get_time()>=deadline){std::free(buffer);return TileStatus::Cancelled;}
        const size_t remaining=size-used;
        const int n=esp_http_client_read(client,reinterpret_cast<char*>(buffer+used),int(remaining<4096?remaining:4096));
        if(n<=0||size_t(n)>remaining){std::free(buffer);return TileStatus::Retry;}
        used+=size_t(n);
    }
    if(!esp_http_client_is_complete_data_received(client)){std::free(buffer);return TileStatus::Invalid;}
    const uint8_t png[]={137,80,78,71,13,10,26,10};
    if(job.config.type==OnlineType::PNG&&(size<45||std::memcmp(buffer,png,sizeof(png)))){std::free(buffer);return TileStatus::Invalid;}
    if(!allowed()||esp_timer_get_time()>=deadline){std::free(buffer);return TileStatus::Cancelled;}
    result.data=buffer;result.bytes=size;return TileStatus::Ready;
}
void worker(void*){
    tw_memory::stack_enter(MemoryOwner::Maps,stack_bytes);
    WifiTemporaryLease lease;
    esp_http_client_handle_t client=nullptr;
    bool connected=false;
    unsigned served=0;
    uint32_t started=millis(),last=started;
    auto close=[&](){
        if(client){esp_http_client_cleanup(client);client=nullptr;}
        if(lease.job!=RadioJob::None)wifi_manager_close_temporary(lease);
        connected=false;
    };
    // The same task owns the radio lease and TLS handle throughout.
    // UI publishes at most one job and does not touch either resource.
    for(;;){
        // Test expiry before taking another job, not only after processing it.
        if(session_stop.load(std::memory_order_acquire)||!policy_allowed()||
           online_session_expired(millis(),started,last,served))session_stop.store(true,std::memory_order_release);
        auto* job=queued.exchange(nullptr,std::memory_order_acq_rel);
        if(job){
            if(!allowed())result.status=TileStatus::Cancelled;
            else{
                if(!connected)connected=wifi_manager_open_temporary(RadioJob::Maps,lease)==WifiTemporaryResult::Connected;
                result.status=connected?fetch(*job,client):TileStatus::Retry;
                if(result.status!=TileStatus::Ready)close();else if(client){esp_http_client_cleanup(client);client=nullptr;}
                if(job->base&&result.status==TileStatus::Ready){
                    if(result_encoding==TileEncoding::MVT){uint8_t* raw=nullptr;size_t n=0;const uint8_t* data=result.data;size_t bytes=result.bytes;if(bytes>=2&&data[0]==0x1f&&data[1]==0x8b){result.status=inflate_gzip(data,bytes,max_png_bytes,raw,n);data=raw;bytes=n;}if(result.status==TileStatus::Ready)result.status=composite_vector(data,bytes,job->key.z,job->base,job->config.opacity);std::free(raw);}
                    else result.status=composite_png(result.data,result.bytes,job->base,job->config.opacity);
                    if(result.status!=TileStatus::Ready||!result.cacheable){std::free(result.data);result.data=nullptr;result.bytes=0;}
                }else if(job->decode&&result.status==TileStatus::Ready){
                    result.status=allowed()?(result_encoding==TileEncoding::MVT?decode_online_vector(result.data,result.bytes,job->key.z,result.pixels):decode_png(result.data,result.bytes,result.pixels)):TileStatus::Cancelled;
                    if(result.status!=TileStatus::Ready||!result.cacheable){std::free(result.data);result.data=nullptr;result.bytes=0;}
                }
            }
            if(job->base){std::free(result.pixels);result.pixels=job->base;job->base=nullptr;}std::free(job);++served;last=millis();
            done.store(true,std::memory_order_release);
        }
        if(session_stop.load(std::memory_order_acquire)||!policy_allowed()||
            online_session_expired(millis(),started,last,served)){
            // Close admission before draining a request racing with expiry.
            // The UI never publishes while session_stop is set.
            session_stop.store(true,std::memory_order_release);
            close();drop_range_memory();
            // Admission and shutdown are serialized by the atomic gate below.
            while(admission.test_and_set(std::memory_order_acquire))vTaskDelay(1);
            auto* tail=queued.exchange(nullptr,std::memory_order_acq_rel);
            if(tail){result.pixels=tail->base;std::free(tail);result.status=TileStatus::Retry;done.store(true,std::memory_order_release);}
            tw_memory::stack_leave(MemoryOwner::Maps,stack_bytes);
            session_running.store(false,std::memory_order_release);
            admission.clear(std::memory_order_release);
            vTaskDelete(nullptr);return;
        }
        vTaskDelay(pdMS_TO_TICKS(20)?pdMS_TO_TICKS(20):1);
    }
}
#endif
}
bool online_session_expired(uint32_t now,uint32_t started,uint32_t last,unsigned served){
    return served>=online_session_tiles||uint32_t(now-started)>=online_session_ms||uint32_t(now-last)>=online_idle_ms;
}
#ifdef TWATCH_SIMULATOR
namespace {bool sim_deferred=false,sim_decode=false,sim_cache=false;OnlineType sim_type=OnlineType::PNG;uint16_t* sim_base=nullptr;uint8_t sim_opacity=100;}
void online_sim_defer(bool defer){sim_deferred=defer;}
bool online_sim_complete(TileStatus status,const uint8_t* data,size_t bytes,int http){
    if(!pending||done.load())return false;
    result.status=status;result.http=http;
    if(status==TileStatus::Ready){
        if(!data||bytes<(sim_type==OnlineType::MVT?1u:45u)||bytes>max_png_bytes)result.status=TileStatus::Invalid;
        else if(sim_decode){
            if(sim_base){
                if(sim_type==OnlineType::MVT){uint8_t* raw=nullptr;size_t n=0;const uint8_t* payload=data;size_t count=bytes;if(bytes>=2&&data[0]==0x1f&&data[1]==0x8b){result.status=inflate_gzip(data,bytes,max_png_bytes,raw,n);payload=raw;count=n;}if(result.status==TileStatus::Ready)result.status=composite_vector(payload,count,result.key.z,sim_base,sim_opacity);std::free(raw);}
                else result.status=composite_png(data,bytes,sim_base,sim_opacity);
            }else result.status=sim_type==OnlineType::MVT?decode_online_vector(data,bytes,result.key.z,result.pixels):decode_png(data,bytes,result.pixels);
            if(result.status==TileStatus::Ready&&sim_cache){
                result.data=static_cast<uint8_t*>(storage_allocate(bytes<1024?1024:bytes));
                if(result.data){std::memcpy(result.data,data,bytes);result.bytes=bytes;result.cacheable=true;result.cache_ttl=online_cache_default_ttl;result.cache_stored=cache_epoch_now();}
            }
        }else{
            result.data=static_cast<uint8_t*>(storage_allocate(bytes<1024?1024:bytes));
            if(result.data){std::memcpy(result.data,data,bytes);result.bytes=bytes;}else result.status=TileStatus::Retry;
        }
    }
    if(sim_base){std::free(result.pixels);result.pixels=sim_base;sim_base=nullptr;}
    done.store(true,std::memory_order_release);return true;
}
#endif
TileStatus online_http_status(int code,int64_t length){
    if(code==404||code==410)return TileStatus::Missing;
    if(code==429||code>=500||code<=0)return TileStatus::Retry;
    if(code!=200||length<45||uint64_t(length)>max_png_bytes)return TileStatus::Invalid;
    return TileStatus::Ready;
}
bool online_request(const OnlineConfig& config,TileKey key,uint32_t revision,bool raster_allowed,bool decode,uint16_t* overlay_base){
    if(pending||(map_auth_active(config.auth)&&vault::state()==vault::State::Locked)||!online_eligible(config,key,raster_allowed)||!policy_allowed())return false;
#ifdef TWATCH_SIMULATOR
    result=OnlineResult{};result.key=key;result.revision=revision;requested_auth=map_auth_active(config.auth);requested_vault_epoch=vault::session_epoch();
    cancelled.store(false);session_stop.store(false);done.store(false);sim_decode=decode;sim_cache=!map_auth_active(config.auth)&&config.cache_enabled&&config.type!=OnlineType::PMTiles;sim_type=config.type;sim_base=overlay_base;sim_opacity=config.opacity;pending=true;
    if(!sim_deferred)online_sim_complete(TileStatus::Retry);return true;
#else
    if(admission.test_and_set(std::memory_order_acquire))return false;
    struct Gate{~Gate(){admission.clear(std::memory_order_release);}} gate;
    bool running=session_running.load(std::memory_order_acquire);
    if(running&&session_stop.load(std::memory_order_acquire))return false;
    if(!running&&(radio_job_busy()||radio_session_active()!=RadioSession::None||
       !tw_memory::optional_stack_ready(stack_bytes,!wifi_manager_powered())))return false;
    auto* mem=storage_allocate(1024);if(!mem)return false;
    auto* job=new(mem) Job{config,key,revision,decode,overlay_base};
    result=OnlineResult{};result.key=key;result.revision=revision;
    cancelled.store(false,std::memory_order_release);done.store(false,std::memory_order_relaxed);
    pending=true;
    if(!running){
        session_stop.store(false,std::memory_order_release);
        session_running.store(true,std::memory_order_release);
    }
    queued.store(job,std::memory_order_release);
    if(!running&&watch_tasks::start_background(worker,"map_https",stack_bytes,nullptr)!=pdPASS){
        queued.store(nullptr);session_running.store(false);pending=false;std::free(job);return false;
    }
    return true;
#endif
}
bool online_poll(OnlineResult& out){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;
    if(cancelled.load(std::memory_order_acquire)||!policy_allowed()||(requested_auth&&(vault::state()==vault::State::Locked||vault::session_epoch()!=requested_vault_epoch))){
        std::free(result.data);std::free(result.pixels);result.pixels=nullptr;result.data=nullptr;result.bytes=0;result.status=TileStatus::Cancelled;
    }
    out=result;result=OnlineResult{};return true;
}
bool online_pending(){return pending;}
void online_cancel(){cancelled.store(true,std::memory_order_release);}
void online_close_session(){online_cancel();session_stop.store(true,std::memory_order_release);}
bool online_session_active(){return session_running.load(std::memory_order_acquire);}
}
