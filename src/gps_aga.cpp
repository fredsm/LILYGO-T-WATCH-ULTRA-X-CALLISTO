#include "gps_aga.h"
#include "gps_aga_protocol.h"
#include "gps_aga_settings.h"
#include "gps_service.h"
#include "storage_manager.h"
#include "network_access.h"
#include "wifi_manager.h"
#include "memory_manager.h"
#include "power_manager.h"
#include "task_policy.h"
#include "tool_policy.h"
#include "timezone.h"
#include "vault_manager.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include <SD.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <new>
#include <strings.h>
#ifndef TWATCH_SIMULATOR
#include "tls_policy.h"
#endif
namespace gps_aga {
namespace {
constexpr unsigned stack_size=8192;
constexpr char path[]="/GPS/orbit.ano", old[]="/GPS/orbit.old", part[]="/GPS/orbit.part";
constexpr auto& vendor_url=assistnow_url;
constexpr auto& vendor_origin=assistnow_origin;
struct Header {uint32_t magic,provider,bytes,crc;};
struct Cache {Header h;uint8_t data[max_bytes];};
Config cfg;
bool loaded=false,session=false,read_tried=false,attempted=false,waiting=false,finished=false,auto_job=false;
bool load_attempted=false;
uint32_t last_load_attempt=0;
bool refresh_tried=false;
bool coverage_probe=false;
uint32_t probe_at=0;
uint32_t last_refresh=0,refresh_delay=0,session_at=0,sent_at=0,next_at=0,media=0;
size_t offset=0;
uint64_t seen[7]{};
Stats info;
Cache* cache=nullptr;
Cache* staging=nullptr; // published by one owned worker; UI consumes after completion
enum class Op { Idle,Read,Download,Write };
Op op=Op::Idle;
std::atomic<bool> done{false},success{false},cancelled{false};
uint32_t provider=0;
uint32_t epoch=0;
uint32_t auth_grant=0;
std::atomic<uint32_t> quota_record{0};
tm download_day{};
tm read_day{};
bool read_day_valid=false;
const char* worker_status="Download failed";
const char* last_save_status="Not saved yet";
bool auth_current(){return maps::map_auth_current(cfg.auth,epoch)&&(!maps::map_auth_active(cfg.auth)||vault::grant_revision()==auth_grant);}
uint32_t fingerprint(const Config& c){return checksum(c.auth.reference,strlen(c.auth.reference),checksum(c.url,strlen(c.url)));}
bool load(bool explicit_request=false){
    if(loaded)return true;
    const auto now=millis();
    if(!explicit_request&&load_attempted&&uint32_t(now-last_load_attempt)<5000)return false;
    load_attempted=true;last_load_attempt=now;
    settings::State persisted;const auto result=settings::load(persisted);
    if(result!=settings::Result::Ok){quota_record=UINT32_MAX;info.status=last_save_status=settings::text(result);return false;}
    cfg=persisted.config;quota_record=persisted.quota;loaded=true;
    provider=fingerprint(cfg);info.status=cfg.enabled?"No cache checked":"Disabled";
    last_save_status=persisted.sequence?"Saved in internal flash":"No configuration saved";
    return true;
}
bool utc(tm& t,unsigned extra_margin=0){
    GpsAidTime trusted;
    if(!timezone_gps_time(trusted))return false;
    // Daily prediction records: don't assert the UTC day if the RTC's
    // uncertainty extends across midnight.
    const auto& u=trusted.utc;
    const unsigned second=u.tm_hour*3600u+u.tm_min*60u+u.tm_sec;
    if(second<trusted.uncertainty||second+trusted.uncertainty+extra_margin>=86400)return false;
    t=u;return true;
}
Cache* allocate(){return static_cast<Cache*>(storage_allocate(sizeof(Cache)));}
void release(Cache*& c){std::free(c);c=nullptr;}
bool valid_cache(const Cache& c){return c.h.magic==0x31414741u&&c.h.provider==provider&&validate(c.data,c.h.bytes)&&c.h.crc==checksum(c.data,c.h.bytes);}
bool read_file(const char* name,Cache& c){
    File f=SD.open(name,FILE_READ);if(!f||f.isDirectory()||f.size()<sizeof(Header))return false;
    if(f.read(reinterpret_cast<uint8_t*>(&c.h),sizeof(Header))!=sizeof(Header)||c.h.bytes>max_bytes||f.size()!=sizeof(Header)+c.h.bytes)return false;
    return f.read(c.data,c.h.bytes)==c.h.bytes&&valid_cache(c);
}
bool read_work(const char*,const void*,size_t){
    crash_mark(CrashLane::Storage,"tool:gps/status","GPS assistance","Read orbit cache");
    StorageAccess access;if(!access)return false;
    staging=allocate();if(!staging)return false;
    const bool primary=read_file(path,*staging);
    if(primary&&(!read_day_valid||validate(staging->data,staging->h.bytes,&read_day)))return true;
    // A valid but expired primary must not hide an eligible previous cache.
    if(read_file(old,*staging)&&(!read_day_valid||validate(staging->data,staging->h.bytes,&read_day)))return true;
    if(read_file(part,*staging)&&(!read_day_valid||validate(staging->data,staging->h.bytes,&read_day)))return true;
    return (primary&&read_file(path,*staging))||read_file(old,*staging)||read_file(part,*staging);
}
bool write_work(const char*,const void* data,size_t n){
    crash_mark(CrashLane::Storage,"tool:gps/status","GPS assistance","Write orbit cache");
    StorageAccess access;if(!access||n!=sizeof(Cache))return false;
    const auto& c=*static_cast<const Cache*>(data);if(!valid_cache(c))return false;
    if(!SD.exists("/GPS")&&!SD.mkdir("/GPS"))return false;
    auto* check=allocate();if(!check)return false;
    auto finish=[&](bool ok){release(check);return ok;};
    // A prior interrupted publication can leave the only usable copy in
    // .part. Recover it before reusing that filename as a staging area.
    const bool primary_good=read_file(path,*check);
    const bool primary_today=primary_good&&validate(check->data,check->h.bytes,&download_day);
    const bool old_good=read_file(old,*check);
    bool old_today=old_good&&validate(check->data,check->h.bytes,&download_day);
    const bool part_good=read_file(part,*check);
    const bool part_today=part_good&&validate(check->data,check->h.bytes,&download_day);
    if(recover_stage(primary_good,primary_today,old_good,old_today,part_good,part_today)){
        if(SD.exists(old)&&!SD.remove(old))return finish(false);
        if(!SD.rename(part,old))return finish(false);
        old_today=part_today;
    }
    if(SD.exists(part)&&!SD.remove(part))return finish(false);
    File f=SD.open(part,FILE_WRITE);if(!f)return finish(false);
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&c.h),sizeof(Header))==sizeof(Header)&&f.write(c.data,c.h.bytes)==c.h.bytes;
    f.flush();f.close();if(!ok)return finish(false);
    ok=read_file(part,*check)&&memcmp(&c.h,&check->h,sizeof(Header))==0&&memcmp(c.data,check->data,c.h.bytes)==0;
    if(!ok)return finish(false);
    // Preserve the last known-good copy even if replacement is interrupted.
    if(SD.exists(path)){
        if(rotate_primary(primary_good,primary_today,old_today)){
            if(SD.exists(old)&&!SD.remove(old))return finish(false);
            if(!SD.rename(path,old))return finish(false);
        }else if(!SD.remove(path))return finish(false);
    }
    return finish(SD.rename(part,path));
}
void complete(bool ok){success.store(ok);done.store(true,std::memory_order_release);}
bool submit(Op kind,void* data,size_t bytes,StorageJobFn fn){
    op=kind;done.store(false);media=storage_stats().media_generation;
    if(!storage_submit_owned_completion(path,data,bytes,fn,media,complete,StoragePriority::Background)){op=Op::Idle;return false;}
    return true;
}
bool start_read(){
    read_day_valid=utc(read_day);
    auto* token=storage_allocate(1);if(!token)return false;
    if(!submit(Op::Read,token,1,read_work))return false;
    info.status="Reading orbit cache";return true;
}
bool start_write(){
    auto* copy=allocate();if(!copy)return false;
    memcpy(&copy->h,&cache->h,sizeof(Header));memcpy(copy->data,cache->data,cache->h.bytes);
    return submit(Op::Write,copy,sizeof(Cache),write_work);
}
#ifndef TWATCH_SIMULATOR
// The registered chipcode stays in Vault; only the HTTPS request contains it.
// Never pass the expanded URL to our network audit or diagnostic records.
constexpr size_t vendor_request_capacity=256;
char* vendor_request(){
    auto* mem=storage_allocate(sizeof(vault::Record));if(!mem){worker_status="Not enough memory for Vault lookup";return nullptr;}
    auto* record=new(mem) vault::Record{};
    char* url=nullptr;
    const auto result=vault::get(ToolId::Gps,cfg.auth.reference,*record);
    if(result!=vault::Result::Ok||!auth_current())worker_status=result==vault::Result::Missing?"Vault reference not found":"Vault lookup denied/unavailable; check GPS permission";
    else if(record->kind!=vault::Kind::Api)worker_status="Vault record must be API Secret";
    else if(!memchr(record->user,0,sizeof(record->user))||strcmp(record->user,assistnow_user))worker_status="Vault username must be gps-aga-chipcode";
    else if(!memchr(record->detail,0,sizeof(record->detail))||strcmp(record->detail,vendor_origin))worker_status="Vault URL/detail must be the u-blox HTTPS origin only";
    else if(!memchr(record->secret,0,sizeof(record->secret))||!chipcode_valid(record->secret))worker_status="Vault secret is not a valid 28-character Chipcode";
    else{
        worker_status="Could not construct AssistNow request";
        url=static_cast<char*>(storage_allocate(vendor_request_capacity));
        if(url){
              size_t n=snprintf(url,vendor_request_capacity,"%s?data=uporb_3&gnss=gps,gal,glo&chipcode=",vendor_url);
            const char hex[]="0123456789ABCDEF";bool valid=true;
            for(const unsigned char* p=reinterpret_cast<const unsigned char*>(record->secret);*p;++p){
                unsigned char c=*p;
                if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9'))url[n++]=char(c);
                else if(c=='+'||c=='/'||c=='='||c=='-'||c=='_'){url[n++]='%';url[n++]=hex[c>>4];url[n++]=hex[c&15];}
                else{valid=false;break;}
            }
            url[n]=0;if(!valid){encryption::clear(url,vendor_request_capacity);std::free(url);url=nullptr;}
        }
    }
    encryption::clear(record,sizeof(*record));std::free(record);if(url)worker_status="Download failed";return url;
}
struct Headers{bool encoded=false;};
bool reserve_request(){
    // Persist only just before an HTTPS attempt, after verifying Vault and
    // local network admission. No HTTP request if the reservation fails.
    settings::State persisted;const auto result=settings::reserve(cfg,download_day,persisted);
    quota_record.store(result==settings::Result::Ok||result==settings::Result::QuotaDenied?persisted.quota:UINT32_MAX);
    if(result!=settings::Result::Ok){worker_status=settings::text(result);return false;}
    return true;
}
esp_err_t header(esp_http_client_event_t* e){
    if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&e->header_value&&!strcasecmp(e->header_key,"Content-Encoding")&&strcasecmp(e->header_value,"identity"))static_cast<Headers*>(e->user_data)->encoded=true;
    return ESP_OK;
}
void worker(void*){
    tw_memory::stack_enter(MemoryOwner::GpsAssist,stack_size);
    WifiTemporaryLease wifi;esp_http_client_handle_t client=nullptr;Headers headers;bool ok=false;char* vendor=nullptr;
    const uint32_t start=millis();
    auto live=[&](){return !cancelled.load()&&network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended&&!power_shutting_down()&&tool_policy_enabled("GPS")&&recovery_operation_allowed(RecoveryOperation::GpsAssistance)&&auth_current()&&uint32_t(millis()-start)<30000;};
    do{
        if(!live()||(auto_job&&!wifi_manager_connected())){worker_status="Refresh cancelled";break;}
        if(wifi_manager_open_temporary(RadioJob::GpsAssist,wifi,auto_job)!=WifiTemporaryResult::Connected){worker_status="Wi-Fi unavailable";break;}
        if(!live()||!network_access_url("GPS assistance",cfg.url)){worker_status="Internet denied";break;}
        if(tw_memory::largest_internal()<20*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<48*1024){worker_status="Not enough TLS memory";break;}
        const bool direct=!strcmp(cfg.url,vendor_url);
        if(direct&&!(vendor=vendor_request()))break;
        esp_http_client_config_t http{};http.url=direct?vendor:cfg.url;http.timeout_ms=3000;http.buffer_size=1024;http.disable_auto_redirect=true;http.event_handler=header;http.user_data=&headers;
        if(!tls_configure_verified(http)){worker_status="TLS unavailable";break;}
        client=esp_http_client_init(&http);if(!client)break;
        uint32_t e=0;if((!direct&&(!maps::map_auth_apply_for(client,cfg.auth,cfg.url,e,ToolId::Gps,"gps-aga")||(maps::map_auth_active(cfg.auth)&&e!=epoch)))||!live()){worker_status="Vault access denied";break;}
        if(esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK||esp_http_client_set_header(client,"Accept","application/octet-stream")!=ESP_OK||!live()||(direct&&!reserve_request())||!live()||esp_http_client_open(client,0)!=ESP_OK)break;
        int64_t length=esp_http_client_fetch_headers(client);bool chunked=esp_http_client_is_chunked_response(client);
        const int status=esp_http_client_get_status_code(client);
        if(status!=200||headers.encoded||(!chunked&&(length<=0||length>max_bytes))){
            worker_status=status==401||status==403?"Provider authentication/entitlement denied":status==429?"Provider request limit reached":"Provider response rejected";break;
        }
        staging=allocate();if(!staging){worker_status="Orbit memory unavailable";break;}
        size_t used=0,cap=chunked?max_bytes:size_t(length);
        while(used<cap&&live()){
            size_t want=cap-used;if(want>2048)want=2048;
            int n=esp_http_client_read(client,reinterpret_cast<char*>(staging->data+used),int(want));
            if(n<=0||size_t(n)>want)break;used+=n;if(esp_http_client_is_complete_data_received(client))break;
        }
        if(!live()||!esp_http_client_is_complete_data_received(client)||(!chunked&&used!=cap)||!validate(staging->data,used,&download_day)){worker_status="Incomplete, stale or invalid orbit data";break;}
        staging->h={0x31414741u,provider,uint32_t(used),checksum(staging->data,used)};ok=true;worker_status="Orbit downloaded";
    }while(false);
    if(client)esp_http_client_cleanup(client);
    if(vendor){encryption::clear(vendor,vendor_request_capacity);std::free(vendor);}
    if(wifi.job!=RadioJob::None)wifi_manager_close_temporary(wifi);
    if(!live())ok=false;
    tw_memory::stack_leave(MemoryOwner::GpsAssist,stack_size);complete(ok);vTaskDelete(nullptr);
}
#endif
bool start_download(bool automatic){
    if(!recovery_operation_allowed(RecoveryOperation::GpsAssistance)){info.status="Blocked by recovery";return false;}
    if(!cfg.enabled){info.status="Enable and save Internet GPS Assistance first";return false;}
    if(op!=Op::Idle){info.status="Download or SD cache operation already in progress";return false;}
    if(!network_access_enabled()){info.status="Global Internet Access is disabled";return false;}
    if(!radio_mode_allows(RadioKind::Wifi)){info.status="Wi-Fi radio is OFF";return false;}
    if(radio_job_busy()||radio_session_active()!=RadioSession::None){info.status="Radio busy; try again when available";return false;}
    if(power_shutting_down()||!tool_policy_enabled("GPS")){info.status="GPS assistance not allowed";return false;}
    if(!utc(download_day,30)){info.status="Need trusted UTC away from day boundary";return false;}
    if(maps::map_auth_active(cfg.auth)&&vault::state()==vault::State::Locked){info.status="Unlock Vault for refresh";return false;}
    if(!tw_memory::optional_stack_ready(stack_size,!wifi_manager_powered())){info.status="Not enough task memory";return false;}
#ifdef TWATCH_SIMULATOR
    (void)automatic;info.status="Provider download unavailable in simulator";return false;
#else
    uint32_t ignored=0;
    const auto quota=quota_record.load();
    if(!strcmp(cfg.url,vendor_url)&&quota!=UINT32_MAX&&!reserve_daily(quota,download_day,ignored)){info.status="Daily request limit (or clock rollback)";return false;}
    epoch=vault::session_epoch();auth_grant=vault::grant_revision();cancelled.store(false);done.store(false);op=Op::Download;auto_job=automatic;worker_status="Download failed";
    if(watch_tasks::start_background(worker,"gps_aga",stack_size,nullptr)!=pdPASS){op=Op::Idle;info.status="Download worker unavailable";return false;}
    info.status="Downloading predictive orbits";return true;
#endif
}
void collect(){
    if(op==Op::Idle||!done.load(std::memory_order_acquire))return;
    auto kind=op;op=Op::Idle;bool ok=success.load();done.store(false);
    if(kind==Op::Read){
        if(ok&&media==storage_stats().media_generation){release(cache);cache=staging;staging=nullptr;info.status="Orbit cache loaded";}else info.status="No usable orbit cache";
    }else if(kind==Op::Download){
        tm day{};
        if(ok&&!cancelled.load()&&auth_current()&&tool_policy_enabled("GPS")&&recovery_operation_allowed(RecoveryOperation::GpsAssistance)&&utc(day)&&validate(staging->data,staging->h.bytes,&day)){
            if(attempted)stop_injection();release(cache);cache=staging;staging=nullptr;offset=0;info.status="Orbit downloaded (RAM)";
            refresh_delay=6u*3600000;
            if(start_write())info.status="Saving orbit cache";
        }else{info.status=worker_status;refresh_delay=!strcmp(cfg.url,vendor_url)?6u*3600000:15u*60000;}
    }else info.status=ok&&media==storage_stats().media_generation?"Orbit cache saved":"Orbit cache not saved";
    release(staging);
}
}
Config config(){load(true);return cfg;}
bool settings_ready(){return loaded;}
const char* configuration_error(const Config& c){
    if(c.version!=1||c.enabled>1||c.automatic>1||!memchr(c.url,0,sizeof(c.url)))return "Invalid configuration";
    if(!maps::valid_map_auth(c.auth))return "Invalid Vault reference: enter the record reference, not the title or Chipcode";
    if(!c.url[0])return c.enabled||maps::map_auth_active(c.auth)?"Enter the HTTPS orbit endpoint":nullptr;
    // The endpoint must never contain a credential or query string.
    for(auto p=c.url;*p;++p)if(static_cast<unsigned char>(*p)<=32||static_cast<unsigned char>(*p)>=127||*p=='?'||*p=='#'||*p=='\\'||*p=='@')return "Endpoint must not contain spaces, credentials or query parameters";
    char origin[129];if(!maps::map_auth_origin(c.url,origin,sizeof(origin)))return "HTTPS endpoint must include the full path; use the u-blox preset";
    if(!strcmp(origin,vendor_origin)){
        if(strcmp(c.url,vendor_url))return "Use the exact u-blox AssistNow endpoint preset";
        if(!maps::map_auth_active(c.auth))return "u-blox requires a Vault API reference (not the Chipcode)";
    }
    return nullptr;
}
const char* save_status(){return last_save_status;}
bool save(const Config& c){
    if(const char* error=configuration_error(c)){last_save_status=error;return false;}
    if(!load(true))return false;
    collect();
    if(op!=Op::Idle){last_save_status=op==Op::Download?"Download in progress; wait or cancel first":"SD cache operation in progress; wait and retry";return false;}
    settings::State persisted;const auto result=settings::save(c,persisted);
    if(result!=settings::Result::Ok){
        if(result==settings::Result::Busy){last_save_status=settings::text(result);return false;}
        // A publication failure may have left a recoverable successor. Do
        // not continue using stale settings until the store is read again.
        stop_injection();release(cache);loaded=false;read_tried=false;refresh_tried=false;
        quota_record=UINT32_MAX;last_save_status=info.status=settings::text(result);return false;
    }
    const bool same=c.enabled==cfg.enabled&&c.automatic==cfg.automatic&&!strcmp(c.url,cfg.url)&&maps::map_auth_equal(c.auth,cfg.auth);
    quota_record=persisted.quota;
    if(same){last_save_status="Configuration saved in internal flash";return true;}
    stop_injection();release(cache);cfg=persisted.config;provider=fingerprint(cfg);read_tried=false;refresh_tried=false;info.status=cfg.enabled?"No cache checked":"Disabled";last_save_status="Saved in internal flash; injection on next GPS start";return true;
}
bool refresh(){if(!load(true))return false;bool ok=start_download(false);if(ok){last_refresh=millis();refresh_tried=true;refresh_delay=15u*60000;}return ok;}
void cancel(){if(op==Op::Download)cancelled.store(true);}
void stop_injection(){if(waiting)gps_service_cancel_aid();waiting=false;finished=true;}
bool uart_busy(){return waiting;}
void session_end(){
    stop_injection();session=false;read_tried=false;
    if(op==Op::Download&&auto_job)cancel();
    release(cache);info.today_frames=0;
}
Stats stats(){load();auto s=info;s.busy=op!=Op::Idle;s.cache_bytes=cache?cache->h.bytes:0;
    tm day{};const auto quota=quota_record.load();
    if(!strcmp(cfg.url,vendor_url)&&utc(day)&&quota!=UINT32_MAX)s.requests_today=(quota>>2)==day_key(day)?int(quota&3):0;
    else s.requests_today=-1;
    return s;
}
void tick(uint32_t now,uint32_t receiver_started,bool owned,bool ready,bool fixed,bool saving){
    if(!loaded&&(!owned||!load()))return; if(!cfg.enabled&&op==Op::Idle)return;
    if(op==Op::Download&&(power_shutting_down()||!network_access_enabled()||!recovery_operation_allowed(RecoveryOperation::GpsAssistance)||(auto_job&&(!owned||saving||power_screen_off()||power_screen_locked()))))cancel();
    collect();
    if(!cfg.enabled||!tool_policy_enabled("GPS")||power_shutting_down()||!recovery_operation_allowed(RecoveryOperation::GpsAssistance)){
        if(cfg.enabled&&!recovery_operation_allowed(RecoveryOperation::GpsAssistance))info.status="Blocked by recovery";
        session_end();return;
    }
    if(!owned){if(session)session_end();else if(op==Op::Idle)release(cache);return;}
    if(!session){session=true;session_at=receiver_started;attempted=false;finished=false;coverage_probe=false;offset=0;memset(seen,0,sizeof(seen));info.accepted=info.rejected=info.unconfirmed=info.retained=0;info.injection="Waiting for time aid";}
    tm day{};bool trusted=utc(day);
    if(!cache&&!read_tried&&trusted&&op==Op::Idle&&!saving&&!power_screen_locked()){read_tried=true;if(!start_read())info.status="Orbit cache unavailable";}
    info.today_frames=0;bool tomorrow_available=false;
    if(cache&&trusted){const auto tomorrow=following_day(day);for(size_t i=0;i<cache->h.bytes;i+=frame_size){
        if(!m10q_predictive_supported(cache->data[i+9]))continue;
        if(same_day(cache->data+i,day))++info.today_frames;
        else if(same_day(cache->data+i,tomorrow))tomorrow_available=true;
    }}
    const bool usable=info.today_frames!=0;
    if(!finished&&!waiting&&!attempted){
        if(!trusted)info.injection="Waiting for synchronized UTC";
        else if(!cache)info.injection="Waiting for orbit cache";
        else if(!usable)info.injection="No orbit data for current UTC day";
        else if(!ready)info.injection="Waiting for receiver time ACK";
    }
    // A prefetch on the final cached day must not replace valid data while
    // it is being injected for the first fix. Refresh after acquisition.
    const bool needs_refresh=!usable||(fixed&&!strcmp(cfg.url,vendor_url)&&!tomorrow_available);
    if(needs_refresh&&cfg.automatic&&trusted&&op==Op::Idle&&!saving&&!power_screen_off()&&!power_screen_locked()&&wifi_manager_connected()&&(!refresh_tried||uint32_t(now-last_refresh)>=refresh_delay)){
        refresh_tried=true;last_refresh=now;refresh_delay=!strcmp(cfg.url,vendor_url)?6u*3600000:15u*60000;start_download(true);
    }
    if(fixed||uint32_t(now-session_at)>60000||saving||power_screen_locked()){if(!finished){stop_injection();info.injection=fixed?"Fix acquired":"Injection window closed";}return;}
    if(waiting&&(!ready||!usable)){stop_injection();info.injection="Orbit injection interrupted";return;}
    if(finished||!ready||!usable)return;
    using gps_aiding::Result;using gps_orbit::Send;
    if(waiting){
        auto ack=gps_service_aid_reply();
        if(ack.result==Result::None&&uint32_t(now-sent_at)<2000)return;
        gps_service_cancel_aid();waiting=false;
        if(ack.result!=Result::Accepted){if(ack.result==Result::Rejected)++info.rejected;else ++info.unconfirmed;stop_injection();info.injection="Orbit ACK missing or rejected";return;}
        ++info.accepted;
    }
    if(attempted&&uint32_t(now-next_at)<50)return;
    const auto observation=gps_service_observation();
    const bool fresh=observation.coverage_valid&&uint32_t(now-observation.coverage_at)<15000;
    if(!attempted&&!fresh){
        if(!coverage_probe){coverage_probe=true;probe_at=now;if(!gps_service_poll_orbits(true))probe_at=now-2000;}
        if(uint32_t(now-probe_at)<2000){info.injection="Checking receiver orbit coverage";return;}
    }
    while(offset<cache->h.bytes){
        const auto* p=cache->data+offset;unsigned gnss=p[9];uint64_t bit=uint64_t(1)<<(p[8]-1);
        if(!m10q_predictive_supported(gnss)||!same_day(p,day)||(seen[gnss]&bit)){offset+=frame_size;continue;}
        if(fresh&&observation.available.contains(gnss,p[8])){seen[gnss]|=bit;offset+=frame_size;++info.retained;continue;}
        auto result=gps_service_send_aid(p,frame_size);
        if(result==Send::Busy)return;
        if(result!=Send::Sent&&result!=Send::Simulated){stop_injection();info.injection="Orbit UART failure";return;}
        seen[gnss]|=bit;offset+=frame_size;attempted=true;next_at=sent_at=now;waiting=result==Send::Sent;
        if(!waiting)++info.accepted;info.injection="Injecting cached orbit";return;
    }
    finished=true;info.injection=info.accepted?"Orbit frames accepted":info.retained?"Receiver already has usable orbits":"No matching orbit frames";
}
}
