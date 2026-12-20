#include "gps_aga_settings.h"
#include "gps_aga_protocol.h"
#include "internal_flash_gate.h"
#include <FFat.h>
#include <cstring>
#include <cstddef>
#ifdef TWATCH_SIMULATOR
#include <Preferences.h>
#else
#include <nvs.h>
#endif

namespace gps_aga::settings {
namespace {
constexpr char first[]="/Settings/gps-aga-0.bin",second[]="/Settings/gps-aga-1.bin";
constexpr char stage[]="/Settings/gps-aga.tmp",marker[]="/Settings/gps-aga.marker";
constexpr const char* slots[]={first,second};
constexpr uint32_t magic=0x31534741u; // AGS1
struct Record {uint32_t magic=0,sequence=0,quota=0;Config config{};uint8_t reserved[3]{};uint32_t crc=0;};
static_assert(sizeof(Config)==373&&sizeof(Record)==392&&offsetof(Record,crc)==388,"GPS settings format");
enum class Read:uint8_t {Missing,Good,Invalid};
bool initialized_this_boot=false,legacy_checked=false;
bool valid_quota(uint32_t q){
    if(!q)return true;const auto key=q>>2,count=q&3;if(count<1||count>2)return false;
    tm date{};date.tm_year=int(key/10000)+100;date.tm_mon=int((key/100)%100)-1;date.tm_mday=int(key%100);
    return day_key(date)==key;
}
bool equal_config(const Config& a,const Config& b){return a.enabled==b.enabled&&a.automatic==b.automatic&&!strcmp(a.url,b.url)&&maps::map_auth_equal(a.auth,b.auth);}
bool valid(const Record& r){return r.magic==magic&&r.sequence&&valid_quota(r.quota)&&!configuration_error(r.config)&&!r.reserved[0]&&!r.reserved[1]&&!r.reserved[2]&&r.crc==checksum(&r,offsetof(Record,crc));}
Read read(const char* path,Record& r){
    if(!FFat.exists(path))return Read::Missing;
    auto f=FFat.open(path,FILE_READ);bool ok=f&&!f.isDirectory()&&f.size()==sizeof(r)&&f.read(reinterpret_cast<uint8_t*>(&r),sizeof(r))==sizeof(r);f.close();
    return ok&&valid(r)?Read::Good:Read::Invalid;
}
bool marker_ready(){
    // Existence alone is evidence that a store was initialized, even if a
    // power loss interrupted this marker's write. Never use it as quota data.
    if(FFat.exists(marker))return true;
    auto f=FFat.open(marker,FILE_WRITE);bool ok=f&&f.write(reinterpret_cast<const uint8_t*>(&magic),sizeof(magic))==sizeof(magic);f.flush();f.close();
    uint32_t check=0;f=FFat.open(marker,FILE_READ);ok=ok&&f&&f.size()==sizeof(check)&&f.read(reinterpret_cast<uint8_t*>(&check),sizeof(check))==sizeof(check)&&check==magic;f.close();return ok;
}
bool write_slot(unsigned target,const Record& r){
    if(FFat.exists(stage)&&!FFat.remove(stage))return false;
    auto f=FFat.open(stage,FILE_WRITE);bool ok=f&&f.write(reinterpret_cast<const uint8_t*>(&r),sizeof(r))==sizeof(r);f.flush();f.close();
    Record check;if(!ok||read(stage,check)!=Read::Good||memcmp(&r,&check,sizeof(r)))return false;
    // Only the inactive slot is replaced. If interrupted after removal,
    // the verified stage and the untouched committed slot permit recovery.
    if(FFat.exists(slots[target])&&!FFat.remove(slots[target]))return false;
    if(!FFat.rename(stage,slots[target]))return false;
    return read(slots[target],check)==Read::Good&&!memcmp(&r,&check,sizeof(r));
}
Result legacy(State& out,bool& present){
    out={};present=false;
#ifdef TWATCH_SIMULATOR
    Preferences nvs;if(!nvs.begin("gps-aga",true))return Result::Unavailable;
    bool ok=true;if(nvs.isKey("provider")){present=true;ok=nvs.getBytesLength("provider")==sizeof(out.config)&&nvs.getBytes("provider",&out.config,sizeof(out.config))==sizeof(out.config);}
    if(nvs.isKey("quota")){present=true;out.quota=nvs.getUInt("quota",UINT32_MAX);}
    nvs.end();if(!ok)return Result::LegacyInvalid;
#else
    nvs_handle_t h;auto err=nvs_open("gps-aga",NVS_READONLY,&h);
    if(err==ESP_ERR_NVS_NOT_FOUND)return Result::Ok;
    if(err!=ESP_OK)return Result::Unavailable;
    size_t size=sizeof(out.config);err=nvs_get_blob(h,"provider",&out.config,&size);
    bool ok=err==ESP_ERR_NVS_NOT_FOUND||(err==ESP_OK&&size==sizeof(out.config));present=err==ESP_OK;
    err=nvs_get_u32(h,"quota",&out.quota);ok=ok&&(err==ESP_OK||err==ESP_ERR_NVS_NOT_FOUND);present=present||err==ESP_OK;
    nvs_close(h);if(!ok)return Result::LegacyInvalid;
#endif
    return configuration_error(out.config)||!valid_quota(out.quota)?Result::LegacyInvalid:Result::Ok;
}
void assign(State& out,const Record& r){out.config=r.config;out.quota=r.quota;out.sequence=r.sequence;}
Record make(const Config& c,uint32_t quota,uint32_t sequence){
    Record r{};r.magic=magic;r.sequence=sequence;r.quota=quota;
    // Compact initialized representation, no credentials or uninitialized
    // trailing bytes. Provider strings are already validated.
    r.config.version=c.version;r.config.enabled=c.enabled;r.config.automatic=c.automatic;strcpy(r.config.url,c.url);strcpy(r.config.auth.reference,c.auth.reference);
    r.crc=checksum(&r,offsetof(Record,crc));return r;
}
Result initial(State& out){
    initialized_this_boot=true;
    if(!FFat.exists("/Settings")&&!FFat.mkdir("/Settings"))return Result::WriteFailed;
    const auto r=make(out.config,out.quota,1);
    // Two verified initial copies before the marker is published. An absent
    // committed file after initialization is never treated as an empty quota.
    if(!write_slot(0,r)||!write_slot(1,r)||!marker_ready())return Result::WriteFailed;
    assign(out,r);return Result::Ok;
}
Result current(State& out,unsigned& active){
    out={};active=0;
    Record r[2];const Read a=read(first,r[0]),b=read(second,r[1]);
    if(a==Read::Invalid||b==Read::Invalid)return Result::Damaged;
    if(a==Read::Missing&&b==Read::Missing){
        if(FFat.exists(marker))return Result::Damaged;
        if(read(stage,r[0])==Read::Good&&r[0].sequence!=1)return Result::Damaged;
        // No committed settings. Only this path consults legacy NVS, and
        // never writes or erases it, including when migration fails.
        bool present=false;const auto result=legacy(out,present);if(result!=Result::Ok)return result;
        return present?initial(out):Result::Ok;
    }
    if(a==Read::Good&&b==Read::Good){
        active=r[1].sequence>r[0].sequence?1:0;const auto& newest=r[active];const auto& older=r[1-active];
        if(newest.sequence==older.sequence){if(newest.sequence!=1||memcmp(&newest,&older,sizeof(newest)))return Result::Damaged;}
        else if(newest.sequence-older.sequence!=1||newest.quota<older.quota)return Result::Damaged;
        if(!marker_ready())return Result::WriteFailed;assign(out,newest);return Result::Ok;
    }
    active=a==Read::Good?0:1;const auto& prior=r[active];
    if(prior.sequence==1&&!FFat.exists(marker)){
        // Interrupted bootstrap before any request could be authorized.
        if(!write_slot(1-active,prior)||!marker_ready())return Result::WriteFailed;
        assign(out,prior);active=0;return Result::Ok;
    }
    // A missing committed slot is recoverable only with a complete staged
    // successor. Forward recovery can conservatively consume an unsent
    // quota reservation, but never restores an older recorded count.
    const unsigned target=1-active;
    auto& pending=r[target];
    if(prior.sequence==UINT32_MAX||read(stage,pending)!=Read::Good||pending.sequence!=prior.sequence+1||pending.quota<prior.quota)return Result::Damaged;
    if(!FFat.rename(stage,slots[target]))return Result::WriteFailed;
    auto& check=r[active]; // previous state no longer needed; reuse bounded scratch
    if(read(slots[target],check)!=Read::Good||memcmp(&pending,&check,sizeof(check))||!marker_ready())return Result::WriteFailed;
    active=target;assign(out,check);return Result::Ok;
}
Result publish(State& out,unsigned active,const Config& c,uint32_t quota){
    if(!out.sequence){State initial_state{};initial_state.config=c;initial_state.quota=quota;auto result=initial(initial_state);if(result==Result::Ok)out=initial_state;return result;}
    if(out.sequence==UINT32_MAX||quota<out.quota)return Result::Damaged;
    if(equal_config(c,out.config)&&quota==out.quota)return Result::Ok;
    const auto next=make(c,quota,out.sequence+1);
    if(!write_slot(1-active,next))return Result::WriteFailed;
    assign(out,next);return Result::Ok;
}
void retire_matching_legacy(const State& state){
    // Earlier firmware intentionally retained its NVS migration source.
    // Only reclaim it on a later boot if an exact normalized configuration
    // and reservation still match a verified FFat slot. Ambiguous legacy
    // data or downgrade changes stay in NVS.
    if(legacy_checked||initialized_this_boot||state.sequence==0)return;legacy_checked=true;
    State old;bool present=false;if(legacy(old,present)!=Result::Ok||!present)return;
    bool match=old.quota==state.quota&&equal_config(old.config,state.config);
    if(!match){Record copy;for(auto* slot:slots)if(read(slot,copy)==Read::Good&&copy.quota==old.quota&&equal_config(copy.config,old.config)){match=true;break;}}
    if(!match)return;
#ifdef TWATCH_SIMULATOR
    Preferences p;if(p.begin("gps-aga",false)){if(p.isKey("provider"))p.remove("provider");if(p.isKey("quota"))p.remove("quota");p.end();}
#else
    nvs_handle_t h;if(nvs_open("gps-aga",NVS_READWRITE,&h)!=ESP_OK)return;
    auto a=nvs_erase_key(h,"provider"),b=nvs_erase_key(h,"quota");if((a==ESP_OK||a==ESP_ERR_NVS_NOT_FOUND)&&(b==ESP_OK||b==ESP_ERR_NVS_NOT_FOUND))nvs_commit(h);nvs_close(h);
#endif
}
}
const char* text(Result r){switch(r){
    case Result::Ok:return "Settings ready";
    case Result::Busy:return "Internal flash busy; retry";
    case Result::Unavailable:return "Settings storage unavailable";
    case Result::LegacyInvalid:return "Legacy GPS settings invalid; preserved";
    case Result::Damaged:return "GPS settings or quota damaged; preserved";
    case Result::WriteFailed:return "Internal flash settings write failed; retry";
    case Result::QuotaDenied:return "Daily request limit (or clock rollback)";
    }return "Settings unavailable";}
Result load(State& out){
    InternalFlashLease gate;if(!gate)return Result::Busy;if(!FFat.begin(false,"/fs"))return Result::Unavailable;
    unsigned active=0;auto result=current(out,active);if(result==Result::Ok)retire_matching_legacy(out);return result;
}
Result save(const Config& c,State& out){
    if(configuration_error(c))return Result::LegacyInvalid;
    InternalFlashLease gate;if(!gate)return Result::Busy;if(!FFat.begin(false,"/fs"))return Result::Unavailable;
    unsigned active=0;auto result=current(out,active);return result==Result::Ok?publish(out,active,c,out.quota):result;
}
Result reserve(const Config& expected,const tm& day,State& out){
    InternalFlashLease gate;if(!gate)return Result::Busy;if(!FFat.begin(false,"/fs"))return Result::Unavailable;
    unsigned active=0;auto result=current(out,active);if(result!=Result::Ok)return result;
    if(!out.sequence||!equal_config(expected,out.config)||!out.config.enabled||strcmp(out.config.url,assistnow_url))return Result::Damaged;
    uint32_t next=0;if(!reserve_daily(out.quota,day,next))return Result::QuotaDenied;
    return publish(out,active,out.config,next);
}
}
