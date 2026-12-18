#include "map_download.h"
#include "fault_recovery.h"
#include "map_online_config.h"
#include "map_remote_archive.h"
#include "map_library_index.h"
#include "map_pack_manager.h"
#include "map_overlay.h"
#include "map_online_worker.h"
#include "storage_manager.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "memory_manager.h"
#include "task_policy.h"
#include "power_manager.h"
#include <Arduino.h>
#include "tls_policy.h"
#include <SD.h>
#include <atomic>
#include <cstring>
#include <strings.h>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <algorithm>
#include <initializer_list>
namespace maps {
namespace {
constexpr unsigned stack_size=8192;
constexpr char staging[]="/maps/downloads/pending.tmp";
constexpr char journal[]="/maps/downloads/pending.meta";
constexpr char split_base[]="/maps/inbox/.map-download/download.pmtiles";
constexpr uint64_t part_size=1024ULL*1024*1024;
constexpr unsigned part_limit=128;
std::atomic<bool> busy{false},pause_requested{false};
std::atomic<DownloadState> state{DownloadState::Idle};
// Bounded atomic snapshot, avoiding non-lock-free 64-bit atomics on Xtensa.
std::atomic<uint32_t> progress_seq{0},received_lo{0},received_hi{0},total_lo{0},total_hi{0};
void progress(uint64_t n,uint64_t t){progress_seq.fetch_add(1);received_lo.store(uint32_t(n));received_hi.store(uint32_t(n>>32));total_lo.store(uint32_t(t));total_hi.store(uint32_t(t>>32));progress_seq.fetch_add(1);}
struct Resume {uint32_t magic=0x4d444c31;DownloadRequest request;char etag[128]{};uint64_t total=0;};
void part_path(unsigned i,char* out,size_t cap){std::snprintf(out,cap,"%s.%03u",split_base,i);}
bool strong_tag(const char* tag){size_t n=std::strlen(tag);return n>=2&&tag[0]=='"'&&tag[n-1]=='"';}
bool same_request(const Resume& m,const DownloadRequest& r){return m.magic==0x4d444c31&&map_auth_equal(m.request.auth,r.auth)&&std::memchr(m.request.url,0,sizeof(m.request.url))&&std::memchr(m.request.destination,0,sizeof(m.request.destination))&&std::memchr(m.etag,0,sizeof(m.etag))&&!std::strcmp(m.request.url,r.url)&&!std::strcmp(m.request.destination,r.destination)&&strong_tag(m.etag)&&m.total&&m.total<=part_limit*part_size;}
bool read_resume(Resume& m){auto f=SD.open(journal,FILE_READ);bool ok=f&&f.size()==sizeof(m)&&f.read(reinterpret_cast<uint8_t*>(&m),sizeof(m))==sizeof(m);f.close();return ok;}
bool write_resume(const Resume& m){auto f=SD.open(journal,FILE_WRITE);if(!f)return false;bool ok=f.write(reinterpret_cast<const uint8_t*>(&m),sizeof(m))==sizeof(m);f.flush();f.close();return ok;}
bool split_transfer(uint64_t size){return size>part_size;}
bool staged_count(const Resume& m,uint64_t& count){count=0;if(!split_transfer(m.total)){auto f=SD.open(staging,FILE_READ);if(f){count=f.size();f.close();}return count<=m.total;}
    bool gap=false;char path[scope_path_capacity];for(unsigned i=0;i<part_limit;++i){part_path(i,path,sizeof(path));auto f=SD.open(path,FILE_READ);if(!f){gap=true;continue;}uint64_t n=f.size();f.close();if(gap||count>=m.total||n>part_size||n>m.total-count)return false;count+=n;if(n<part_size)gap=true;}return true;}
bool clear_staging(){bool ok=true;for(const char* p:{staging,journal,"/maps/inbox/.map-download/download.pmtiles.parts"})if(SD.exists(p)&&!SD.remove(p))ok=false;char path[scope_path_capacity];for(unsigned i=0;i<part_limit;++i){part_path(i,path,sizeof(path));if(SD.exists(path)&&!SD.remove(path))ok=false;}return ok;}
bool suffix(const char* p,const char* ext){size_t a=std::strlen(p),b=std::strlen(ext);return a>=b&&!std::strcmp(p+a-b,ext);}
bool policy(){return !pause_requested.load()&&network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended&&!power_shutting_down();}
bool dirs(const char* p){return SD.exists(p)||SD.mkdir(p);}
bool destination_clear(const char* destination){if(SD.exists(destination))return false;char path[scope_path_capacity+16];std::snprintf(path,sizeof(path),"%s.parts",destination);if(SD.exists(path))return false;for(unsigned i=0;i<part_limit;++i){std::snprintf(path,sizeof(path),"%s.%03u",destination,i);if(SD.exists(path))return false;}return true;}
bool prepare(const char* destination){
    if(!dirs("/maps")||!dirs(map_data_root)||!dirs("/maps/downloads"))return false;
    char parent[scope_path_capacity];std::snprintf(parent,sizeof(parent),"%s",destination);*std::strrchr(parent,'/')=0;
    for(char* p=parent+std::strlen(map_data_root);*p;++p)if(*p=='/'){*p=0;bool ok=dirs(parent);*p='/';if(!ok)return false;}
    return dirs(parent)&&destination_clear(destination);
}
#ifndef TWATCH_SIMULATOR
struct DownloadHeaders{char etag[128]{},range[96]{};bool encoded=false;};
esp_err_t download_header(esp_http_client_event_t* e){
    if(e->event_id==HTTP_EVENT_ON_HEADER&&e->user_data&&e->header_key&&e->header_value){
        auto& h=*static_cast<DownloadHeaders*>(e->user_data);
        if(!strcasecmp(e->header_key,"ETag")&&std::strlen(e->header_value)<sizeof(h.etag))std::snprintf(h.etag,sizeof(h.etag),"%s",e->header_value);
        if(!strcasecmp(e->header_key,"Content-Range")&&std::strlen(e->header_value)<sizeof(h.range))std::snprintf(h.range,sizeof(h.range),"%s",e->header_value);
        if(!strcasecmp(e->header_key,"Content-Encoding")&&strcasecmp(e->header_value,"identity"))h.encoded=true;
    }return ESP_OK;
}
void worker(void* payload){
    auto* req=static_cast<DownloadRequest*>(payload);
    tw_memory::stack_enter(MemoryOwner::Maps,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;
    DownloadState final=DownloadState::Failed;
    uint8_t* buffer=nullptr;
    const uint32_t generation=storage_stats().media_generation;
    uint32_t auth_epoch=0;bool auth_resolved=false;
    auto current=[&](){return (!auth_resolved||map_auth_current(req->auth,auth_epoch))&&policy()&&storage_stats().media_generation==generation&&storage_stats().accepting;};
    do{
        if(!current()||!network_access_url("Maps download",req->url))break;
        Resume meta{};uint64_t count=0;
        {StorageAccess lease;if(!lease||!prepare(req->destination)||!dirs(map_inbox_root)||!dirs("/maps/inbox/.map-download"))break;
         if(read_resume(meta)){if(!same_request(meta,*req)||!staged_count(meta,count))break;}else{meta=Resume{};meta.request=*req;if(SD.exists(staging)||SD.exists(journal)||SD.exists("/maps/inbox/.map-download/download.pmtiles.000"))break;}}
        bool resuming=count>0;
        if(wifi_manager_open_temporary(RadioJob::Maps,wifi)!=WifiTemporaryResult::Connected)break;
        if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024)break;
        DownloadHeaders headers;esp_http_client_config_t cfg{};cfg.event_handler=download_header;cfg.user_data=&headers;cfg.url=req->url;cfg.timeout_ms=5000;cfg.buffer_size=1024;cfg.disable_auto_redirect=true;
        if(!tls_configure_verified(cfg))break;client=esp_http_client_init(&cfg);if(!client)break;
        esp_http_client_set_header(client,"Accept-Encoding","identity");
        if(!map_auth_apply(client,req->auth,req->url,auth_epoch))break;auth_resolved=true;if(!current())break;
        if(!resuming||count<meta.total){
            if(resuming){char range[64];std::snprintf(range,sizeof(range),"bytes=%llu-",(unsigned long long)count);esp_http_client_set_header(client,"Range",range);esp_http_client_set_header(client,"If-Match",meta.etag);}
            if(!current()||esp_http_client_open(client,0)!=ESP_OK)break;
            int64_t length=esp_http_client_fetch_headers(client);
            int code=esp_http_client_get_status_code(client);
            if(headers.encoded||esp_http_client_is_chunked_response(client)||length<=0)break;
            if(resuming){
                uint64_t remote_total=0;if(code!=206||!parse_map_content_range(headers.range,count,uint64_t(length),remote_total)||remote_total!=meta.total||uint64_t(length)!=meta.total-count||std::strcmp(meta.etag,headers.etag))break;
            }else{
                if(code!=200||uint64_t(length)>part_size*part_limit||(!suffix(req->destination,".pmtiles")&&uint64_t(length)>gpx_file_limit))break;
                meta.total=uint64_t(length);meta.request=*req;std::snprintf(meta.etag,sizeof(meta.etag),"%s",headers.etag);
                // A stable strong ETag is required for safe resume.
                if(!strong_tag(meta.etag))break;
            }
            {StorageAccess lease;if(!lease||SD.totalBytes()<SD.usedBytes()||meta.total-count>SD.totalBytes()-SD.usedBytes()||!write_resume(meta))break;}
            buffer=static_cast<uint8_t*>(storage_allocate(4096));if(!buffer)break;
            state.store(DownloadState::Downloading);progress(count,meta.total);
            while(count<meta.total&&current()){
                uint64_t room=split_transfer(meta.total)?part_size-count%part_size:meta.total-count;
                size_t want=size_t(std::min<uint64_t>(4096,std::min(room,meta.total-count)));
                int n=esp_http_client_read(client,reinterpret_cast<char*>(buffer),int(want));if(n<=0||size_t(n)>want)break;
                {StorageAccess lease;if(!lease)break;char path[scope_path_capacity];if(split_transfer(meta.total))part_path(unsigned(count/part_size),path,sizeof(path));else std::snprintf(path,sizeof(path),"%s",staging);
                 auto file=SD.open(path,FILE_APPEND);if(!file)break;uint64_t expected=split_transfer(meta.total)?count%part_size:count;bool ok=file.size()==expected&&file.write(buffer,n)==size_t(n);file.flush();file.close();if(!ok)break;}
                count+=n;progress(count,meta.total);vTaskDelay(1);
            }
            if(count!=meta.total||!current()||!esp_http_client_is_complete_data_received(client))break;
        }
        if(!current())break;progress(count,meta.total);
        if(client){esp_http_client_cleanup(client);client=nullptr;}if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
        state.store(DownloadState::Validating);
        // Use a managed inbox name for format validation; never publish unvalidated data.
        {StorageAccess lease;if(!lease||!current()||!dirs(map_inbox_root))break;
         char candidate[scope_path_capacity];const char* ext=std::strrchr(req->destination,'.');int n=std::snprintf(candidate,sizeof(candidate),"/maps/inbox/.map-download/download%s",ext);
         if(n<0||size_t(n)>=sizeof(candidate)||SD.exists(candidate)||SD.exists(req->destination))break;
         if(split_transfer(meta.total)){
             if(!suffix(candidate,".pmtiles"))break;
             const char* manifest="/maps/inbox/.map-download/download.pmtiles.parts";
             if(!SD.exists(manifest)){auto file=SD.open(manifest,FILE_WRITE);if(!file)break;char text[96];int len=std::snprintf(text,sizeof(text),"PMTSPLIT1\n%llu\n%llu\n",(unsigned long long)part_size,(unsigned long long)meta.total);bool ok=len>0&&size_t(len)<sizeof(text)&&file.write(reinterpret_cast<const uint8_t*>(text),len)==size_t(len);file.flush();file.close();if(!ok){SD.remove(manifest);break;}}
             PackOperation op;op.action=PackAction::Import;std::snprintf(op.source,sizeof(op.source),"%s",candidate);std::snprintf(op.destination,sizeof(op.destination),"%s",req->destination);PackOutcome out;
             if(!policy()||!manage_pack(op,out)||!out.success)break;
         }else{
             if(!SD.rename(staging,candidate))break;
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
         if(!valid||!policy()||!destination_clear(req->destination)||!SD.rename(candidate,req->destination)){SD.rename(candidate,staging);break;}
         }
         SD.remove(journal);
         auto* memory=storage_allocate(sizeof(LibraryIndex));if(memory){auto* lib=new(memory) LibraryIndex{};refresh_library_index(*lib);std::free(lib);}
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
    if(!valid_map_auth(r.auth)||!std::memchr(r.url,0,sizeof(r.url))||!std::memchr(r.destination,0,sizeof(r.destination))||!valid_https_map_url(r.url)||!map_data_path(r.destination)||!in_folder(r.destination,map_data_root))return false;
    const char* path=r.destination+std::strlen(map_data_root);if(*path!='/'||!std::strchr(path+1,'/'))return false;
    return valid_archive_path(r.destination)||suffix(r.destination,".gpx")||suffix(r.destination,".geojson")||suffix(r.destination,".kml");
}
bool map_download_start(const DownloadRequest& request){
    if(!recovery_operation_allowed(RecoveryOperation::MapDownload)||!valid_download_request(request)||busy.load()||!storage_stats().accepting||!network_access_enabled()||!radio_mode_allows(RadioKind::Wifi)||radio_job_busy()||online_session_active())return false;
#ifdef TWATCH_SIMULATOR
    return false;
#else
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered()))return false;
    auto* p=storage_allocate(1024);if(!p)return false;auto* job=new(p) DownloadRequest(request);
    pause_requested.store(false);progress(0,0);busy.store(true);state.store(DownloadState::Connecting);
    if(watch_tasks::start_background(worker,"map_download",stack_size,job)!=pdPASS){std::free(job);busy.store(false);state.store(DownloadState::Failed);return false;}return true;
#endif
}
bool map_download_discard(){if(busy.load())return false;StorageExclusiveAccess lease;if(!lease)return false;bool ok=clear_staging();if(ok){progress(0,0);state.store(DownloadState::Idle);}return ok;}
void map_download_pause(){pause_requested.store(true);}
bool map_download_busy(){return busy.load();}
DownloadProgress map_download_progress(){DownloadProgress p;p.state=state.load();for(unsigned i=0;i<3;++i){auto seq=progress_seq.load();if(seq&1)continue;uint64_t n=(uint64_t(received_hi.load())<<32)|received_lo.load(),t=(uint64_t(total_hi.load())<<32)|total_lo.load();if(seq==progress_seq.load()){p.received=n;p.total=t;break;}}return p;}
}
