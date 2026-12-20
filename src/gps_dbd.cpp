#include "gps_dbd.h"
#include "gps_service.h"
#include "storage_manager.h"
#include "secure_storage.h"
#include "timezone.h"
#include "tool_policy.h"
#include "fault_recovery.h"
#include "crash_history.h"
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

namespace gps_dbd {
namespace {
constexpr const char* slots[]={"/GPS/receiver-a.dbd","/GPS/receiver-b.dbd"};
struct Context {
    gps_orbit::Identity identity;
    char key[33]{};
    uint32_t epoch=0,grant=0,revision=0,media=0,session=0,utc=0,uncertainty=0;
};
Context live,work;
bool active=false,read_tried=false,read_abandoned=false,capture_tried=false,restoring=false,waiting=false,capturing=false;
uint32_t session=0,started=0,capture_at=0,sent_at=0,last_saved=0,read_at=0,capture_attempt=0;
bool saved_once=false;
bool checking_coverage=false;
uint32_t coverage_requested=0;
Stats evidence;
unsigned offset=0;
Blob* blob=nullptr;
Blob* staging=nullptr; // worker publishes only through done's release/acquire
enum class Job:uint8_t {None,Read,Write};
Job job=Job::None;
std::atomic<bool> done{false},ok{false};
const char* message="No backup checked";
Blob* allocate(){auto* p=storage_allocate(sizeof(Blob));return p?new(p) Blob:nullptr;}
void release(Blob*& p){if(p){encryption::clear(p,sizeof(Blob));std::free(p);p=nullptr;}}
bool current(const Context& c){
    auto sd=storage_stats();
    return c.epoch==vault::session_epoch()&&c.grant==vault::grant_revision()&&
        c.revision==secure_storage::gps_database_revision()&&vault::state()!=vault::State::Locked&&
        sd.media_generation==c.media&&sd.media&&!sd.usb_owned&&
        tool_policy_enabled("GPS")&&recovery_operation_allowed(RecoveryOperation::GpsAssistance);
}
struct Buffer {uint8_t* p;size_t left,used=0;};
bool memory_in(void* v,uint8_t* p,size_t n){auto& b=*static_cast<Buffer*>(v);if(n>b.left-b.used)return false;memcpy(p,b.p+b.used,n);b.used+=n;return true;}
bool memory_out(void* v,const uint8_t* p,size_t n){auto& b=*static_cast<Buffer*>(v);if(n>b.left-b.used)return false;memcpy(b.p+b.used,p,n);b.used+=n;return true;}
bool file_in(void* v,uint8_t* p,size_t n){return static_cast<File*>(v)->read(p,n)==n;}
bool file_out(void* v,const uint8_t* p,size_t n){return static_cast<File*>(v)->write(p,n)==n;}
enum class Slot:uint8_t {Missing,Invalid,Unavailable,Good};
Slot read_slot(unsigned i,Blob& b){
    if(!current(work))return Slot::Unavailable;
    File f=SD.open(slots[i],FILE_READ);
    if(!f)return storage_path_missing(slots[i])?Slot::Missing:Slot::Unavailable;
    auto size=f.size();
    if(size<encryption::vault_encrypted_size(sizeof(Header)+20)||size>encryption::vault_encrypted_size(sizeof(Blob))){f.close();return Slot::Invalid;}
    Buffer output{reinterpret_cast<uint8_t*>(&b),sizeof(b)};
    auto result=vault::crypt_stream(ToolId::Gps,work.key,false,size,file_in,&f,memory_out,&output);
    f.close();
    if(!current(work))return Slot::Unavailable;
    if(result==vault::Result::Authentication||result==vault::Result::Invalid)return Slot::Invalid;
    if(result!=vault::Result::Ok)return Slot::Unavailable;
    return valid(b,output.used)&&b.h.identity.matches(work.identity)?Slot::Good:Slot::Invalid;
}
// Read both authenticated slots without keeping two plaintext dumps in RAM.
int newest(Blob& scratch,bool& unavailable){
    auto usable=[&](){return eligible(scratch.h,work.identity,work.utc,work.uncertainty);};
    auto a=read_slot(0,scratch);
    const bool first_good=a==Slot::Good&&usable();
    const auto first=first_good?scratch.h.utc:0;
    auto b=read_slot(1,scratch);
    unavailable=a==Slot::Unavailable||b==Slot::Unavailable;
    if(b==Slot::Good&&usable()&&scratch.h.utc>=first)return 1;
    if(first_good){if(read_slot(0,scratch)==Slot::Good&&usable())return 0;unavailable=true;}
    return -1;
}
bool read_work(const char*,const void*,size_t){
    crash_mark(CrashLane::Storage,"tool:gps/status","GPS assistance","Read receiver backup");
    StorageAccess access;if(!access||!current(work))return false;
    staging=allocate();if(!staging)return false;
    bool unavailable=false;return newest(*staging,unavailable)>=0&&current(work);
}
bool write_work(const char*,const void* data,size_t size){
    crash_mark(CrashLane::Storage,"tool:gps/status","GPS assistance","Save receiver backup");
    StorageAccess access;if(!access||!current(work))return false;
    const auto& b=*static_cast<const Blob*>(data);
    if(!valid(b,size)||!b.h.identity.matches(work.identity))return false;
    auto* scratch=allocate();if(!scratch)return false;
    bool unavailable=false;const int prior=newest(*scratch,unavailable);
    // Unknown I/O or permission failure must not destroy a previous backup.
    bool saved=false;
    if(!unavailable&&current(work)&&(SD.exists("/GPS")||SD.mkdir("/GPS"))){
        const unsigned target=prior==0?1:0;
        if(!SD.exists(slots[target])||SD.remove(slots[target])){
            File f=SD.open(slots[target],FILE_WRITE);
            if(f){
                Buffer input{const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(&b)),size};
                auto rc=vault::crypt_stream(ToolId::Gps,work.key,true,size,memory_in,&input,file_out,&f);
                f.flush();f.close();
                saved=rc==vault::Result::Ok&&current(work)&&read_slot(target,*scratch)==Slot::Good&&
                    scratch->h.bytes==b.h.bytes&&memcmp(&scratch->h,&b.h,sizeof(Header))==0&&
                    memcmp(scratch->data,b.data,b.h.bytes)==0;
            }
        }
    }
    release(scratch);return saved;
}
void complete(bool result){ok.store(result);done.store(true,std::memory_order_release);}
bool submit(Job kind,void* payload,size_t size,StorageJobFn fn){
    work=live;job=kind;done.store(false);
    if(!storage_submit_sensitive_completion("/GPS",payload,size,fn,work.media,complete)){
        job=Job::None;return false;
    }
    return true;
}
void collect(){
    if(job==Job::None||!done.load(std::memory_order_acquire))return;
    auto kind=job;job=Job::None;bool success=ok.load()&&current(work);
    if(kind==Job::Read){
        if(success&&active&&!read_abandoned&&work.session==live.session&&!blob&&uint32_t(millis()-read_at)<5000){
            blob=staging;staging=nullptr;message="Backup authenticated";
            evidence.age_seconds=int(work.utc-blob->h.utc);evidence.expected=blob->h.count;
        }
        else if(active&&work.session==live.session)message="No usable receiver backup";
        release(staging);
    }else{
        if(success){last_saved=millis();saved_once=true;capture_tried=false;message="Receiver backup saved";}
        else message="Receiver backup not saved";
    }
}
void stop_transfer(){
    if(capturing)gps_service_end_dbd();
    if(waiting)gps_service_cancel_aid();
    capturing=restoring=waiting=false;offset=0;release(blob);
}
void restore(uint32_t now,bool ready,bool fixed,const gps_orbit::Observation& observation){
    if(!blob)return;
    GpsAidTime time;
    if(fixed||uint32_t(now-started)>60000||!timezone_gps_time(time)||
       !eligible(blob->h,observation.identity,time.epoch,time.uncertainty)){
        message=fixed?"Fix acquired; backup skipped":"Backup expired, incompatible or restore window closed";
        stop_transfer();return;
    }
    if(!restoring&&retained(blob->h,observation,now)){
        message="Receiver retained backup orbits";stop_transfer();return;
    }
    if(!ready||(!restoring&&!observation.coverage_valid&&uint32_t(now-started)<5000))return;
    restoring=true;
    if(waiting){
        auto ack=gps_service_aid_reply();
        if(ack.result==gps_aiding::Result::None&&uint32_t(now-sent_at)<2000)return;
        gps_service_cancel_aid();waiting=false;
        if(ack.result!=gps_aiding::Result::Accepted){message="Receiver backup ACK missing or rejected";stop_transfer();return;}
        ++evidence.accepted;
    }
    if(offset==blob->h.bytes){
        message="Receiver database accepted";stop_transfer();
        // A complete ACK sequence is not proof that the receiver considers
        // all orbits usable. Refresh actual NAV-ORB before provider injection.
        if(gps_service_poll_orbits(true)){checking_coverage=true;coverage_requested=now;}
        return;
    }
    auto n=length(blob->data+offset,blob->h.bytes-offset);
    auto result=n?gps_service_send_dbd(blob->data+offset,n):gps_orbit::Send::Partial;
    if(result==gps_orbit::Send::Busy)return;
    if(result!=gps_orbit::Send::Sent){message="Receiver backup UART failure";stop_transfer();return;}
    offset+=n;sent_at=now;waiting=true;message="Restoring receiver database";
}
}
void end(){
    if(capturing||restoring||waiting)message="Receiver backup interrupted";
    active=false;stop_transfer();checking_coverage=false;read_abandoned=true;read_tried=capture_tried=false;
}
bool busy(){return checking_coverage||capturing||restoring||(active&&blob&&read_tried)||
    (active&&live.key[0]&&!read_abandoned&&(!read_tried||(job==Job::Read&&work.session==live.session)));}
bool wire_busy(){return capturing||restoring||checking_coverage;}
const char* status(){return message;}
Stats stats(){return evidence;}
void tick(uint32_t now,uint32_t receiver_started,bool owned,bool ready,bool fixed,bool live_fix,bool quiet){
    collect();
    if(!owned||quiet){
        if(active){if(capturing||restoring)message="Receiver backup interrupted";stop_transfer();checking_coverage=false;read_abandoned=true;read_tried=true;}
        return;
    }
    const auto obs=gps_service_observation();
    if(!active){
        active=true;started=receiver_started;capture_attempt=now-1000;live={};live.session=++session;read_tried=capture_tried=read_abandoned=false;
        evidence={};checking_coverage=false;
        live.epoch=vault::session_epoch();live.grant=vault::grant_revision();live.revision=secure_storage::gps_database_revision();
        live.media=storage_stats().media_generation;
        if(!secure_storage::gps_database_key(live.key))message="Backup disabled: choose Vault key";
        else message="Waiting for receiver identity";
    }
    if(!live.key[0])return;
    if(!current(live)||!storage_stats().accepting){stop_transfer();checking_coverage=false;read_abandoned=read_tried=capture_tried=true;message="Backup unavailable: Vault, policy or SD";return;}
    if(!obs.identity.complete()){if(blob)stop_transfer();if(uint32_t(now-started)>=15000){read_tried=true;checking_coverage=false;message="Receiver identity unverified";}return;}
    if(!live.identity.complete())live.identity=obs.identity;
    if(!live.identity.matches(obs.identity)){stop_transfer();checking_coverage=false;read_abandoned=read_tried=capture_tried=true;message="Receiver identity changed";return;}
    if(checking_coverage){
        if(!fixed&&uint32_t(now-coverage_requested)<2000&&(!obs.coverage_valid||int32_t(obs.coverage_at-coverage_requested)<0))return;
        checking_coverage=false;
    }
    if(capturing){
        auto result=gps_service_dbd_progress();
        if(result.state==CaptureState::Receiving&&uint32_t(now-capture_at)<25000)return;
        gps_service_end_dbd();capturing=false;
        if(result.state==CaptureState::Complete){
            blob->h.bytes=result.bytes;blob->h.count=result.count;
            evidence.captured=result.count;
            const size_t size=sizeof(Header)+result.bytes;
            auto* payload=blob;blob=nullptr;
            if(valid(*payload,size)){
                if(submit(Job::Write,payload,size,write_work)){message="Saving receiver database";return;}
            }else release(payload);
        }else release(blob);
        message="Incomplete receiver database; not saved";return;
    }
    if(blob){restore(now,ready,fixed,obs);return;}
    if(job!=Job::None){
        // Never let a queued job belonging to a previous physical session
        // prevent provider assistance in this session.
        if(work.session!=live.session){read_abandoned=read_tried=true;message="Previous backup job pending";return;}
        if(job==Job::Read&&(fixed||uint32_t(now-read_at)>=5000)){read_abandoned=true;message="Backup read window closed";}
        return;
    }
    if(!read_tried){
        read_tried=true;
        GpsAidTime time;
        if(!fixed&&uint32_t(now-started)<15000&&timezone_gps_time(time)){
            live.utc=uint32_t(time.epoch);live.uncertainty=time.uncertainty;
            auto* token=storage_allocate(1);
            read_at=now;if(token&&submit(Job::Read,token,1,read_work)){message="Reading receiver backup";return;}
            message="Backup read unavailable";
        }else message=fixed?"Fix acquired; backup read skipped":"Backup read skipped: no trusted time or late";
    }
    // Capture only after a live fix and a fresh idle orbit report. Provider
    // predictions and broadcast ephemeris also qualify; the receiver owns
    // the combined database and decides which records are dumpable.
    // No forced wake, shutdown delay or rail extension. Failed dumps do not retry
    // in this physical receiver session; periodic saves at most every 30 minutes.
    if(!live_fix||uint32_t(now-started)<60000||!capture_ready(obs,now))return;
    if(capture_tried||uint32_t(now-capture_attempt)<1000)return;
    capture_attempt=now;
    if(saved_once&&uint32_t(now-last_saved)<1800000)return;
    GpsAidTime time;if(!timezone_gps_time(time))return;
    blob=allocate();if(!blob){capture_tried=true;message="Backup PSRAM unavailable";return;}
    blob->h=Header{};blob->h.identity=obs.identity;blob->h.coverage=obs.available;
    blob->h.utc=live.utc=uint32_t(time.epoch);blob->h.uncertainty=live.uncertainty=time.uncertainty;
    auto result=gps_service_begin_dbd(blob->data,capacity);
    if(result==gps_orbit::Send::Busy){release(blob);return;}
    capture_tried=true;
    if(result!=gps_orbit::Send::Sent){release(blob);message="Receiver dump unavailable";return;}
    capturing=true;capture_at=now;message="Capturing receiver database";
}
#ifdef TWATCH_SIMULATOR
static bool sim_context(const gps_orbit::Identity& id,uint32_t utc){
    if(job!=Job::None||active)return false;
    live={};live.identity=id;live.utc=utc;live.uncertainty=5;live.session=++session;
    live.epoch=vault::session_epoch();live.grant=vault::grant_revision();
    live.revision=secure_storage::gps_database_revision();live.media=storage_stats().media_generation;
    return secure_storage::gps_database_key(live.key)&&current(live);
}
bool sim_store(const Blob& sample){
    if(!valid(sample,sizeof(Header)+sample.h.bytes)||!sim_context(sample.h.identity,sample.h.utc))return false;
    auto* copy=allocate();if(!copy)return false;
    const auto n=sizeof(Header)+sample.h.bytes;memcpy(copy,&sample,n);
    if(!submit(Job::Write,copy,n,write_work))return false;
    const bool success=done.load(std::memory_order_acquire)&&ok.load();collect();return success;
}
bool sim_load(const gps_orbit::Identity& id,uint32_t utc,Blob& out){
    if(!sim_context(id,utc))return false;
    auto* token=storage_allocate(1);if(!token)return false;
    active=true;read_abandoned=false;read_at=millis();
    if(!submit(Job::Read,token,1,read_work)){end();return false;}
    collect();const bool success=blob!=nullptr;
    if(success)memcpy(&out,blob,sizeof(Header)+blob->h.bytes);
    end();return success;
}
#endif

}
