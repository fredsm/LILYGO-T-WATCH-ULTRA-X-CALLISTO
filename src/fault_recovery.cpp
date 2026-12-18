#include "fault_recovery.h"
#include "crash_history.h"
#include "startup_trace.h"
#include "shortcut_registry.h"
#include <Arduino.h>
#ifdef TWATCH_SIMULATOR
#include <Preferences.h>
#else
#include <nvs.h>
#include <esp_err.h>
#endif
#include <atomic>
#include <bitset>
#include <cstring>
#include <cstddef>

namespace {
// Persistent identities are hashes of stable catalog references, not enum
// ordinals. Keep decisions across firmware updates and ordinary power cycles.
constexpr unsigned ops=unsigned(RecoveryOperation::Count);
constexpr unsigned capacity=72;
static_assert(TOOL_CATALOG_COUNT<=64&&TOOL_CATALOG_COUNT+ops<=capacity,"Expand recovery policy");
constexpr uint32_t version=0x47465201;
constexpr uint32_t compact_version=0x47465202;
constexpr uint32_t stable_ms=30000;
struct Entry { uint32_t key; uint8_t strikes; uint8_t reserved[3]; };
struct State {
    uint32_t version;
    uint8_t early, safe;
    uint8_t rescue,reserved;
    Entry entries[capacity];
    uint32_t checksum;
};
static_assert(sizeof(State)<1024,"Recovery state must remain small");
static_assert(sizeof(State)>12+5*capacity,"Distinct legacy and compact formats");
State state{};
// Only needed during an explicit flash transaction (max 372 bytes on the
// 10 KiB UI stack). Legacy records load directly into state as before.
using StorageBuffer = uint8_t[12+5*capacity];
const char* storage_error="None";
std::bitset<capacity> trials;
std::bitset<TOOL_CATALOG_COUNT> released_shortcuts;
bool saved=true,booted=false,stable=false;
bool policy_deferred=false;
uint32_t boot_at=0;
std::atomic<uint32_t> blocked_low{0},blocked_high{0},blocked_ops{0},errors{0};
std::atomic<bool> safe{false};
const char* const op_refs[]={"gfr:maps/index","gfr:maps/overlays","gfr:maps/waypoints","gfr:maps/search-index","gfr:maps/car-history","gfr:gps/assistance","gfr:gps/external","gfr:maps/download"};
const char* const op_names[]={"Maps: basemap index","Maps: saved overlays","Maps: waypoint layers","Maps: search index builder","Maps: car location history","GPS: Internet assistance","GPS: External provider","Maps: Download Map Data"};
uint32_t hash(const char* s){uint32_t h=2166136261u;while(*s)h=(h^uint8_t(*s++))*16777619u;return h?h:1;}
uint32_t checksum_bytes(const void* data,size_t n){uint32_t h=2166136261u;auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
uint32_t checksum(){return checksum_bytes(&state,offsetof(State,checksum));}
bool core(const char* ref){
    return ref&&(!strcmp(ref,"Diagnostics")||!strcmp(ref,"Task Manager")||
        !strcmp(ref,"Memory Details")||!strcmp(ref,"Tools Manager")||!strcmp(ref,"Settings"));
}
int slot(uint32_t key){for(unsigned i=0;i<capacity;++i)if(state.entries[i].key==key)return int(i);return -1;}
bool blocked(uint32_t key){int i=slot(key);return i>=0&&state.entries[i].strikes&&!trials[i];}
void publish(){
    uint32_t lo=0,hi=0,opmask=0;
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){
        const char* ref=tool_catalog_entry(i)->reference;
        if(!core(ref)&&blocked(hash(ref))){if(i<32)lo|=1u<<i;else hi|=1u<<(i-32);}
    }
    for(unsigned i=0;i<ops;++i)if(blocked(hash(op_refs[i])))opmask|=1u<<i;
    blocked_low.store(lo);blocked_high.store(hi);blocked_ops.store(opmask);safe.store(state.safe!=0);
}
bool valid_state(){
    if(state.safe>1||state.rescue>1||(state.rescue&&!state.safe))return false;
    for(unsigned i=0;i<capacity;++i){
        const auto& e=state.entries[i];if(bool(e.key)!=bool(e.strikes))return false;
        if(e.key)for(unsigned j=0;j<i;++j)if(state.entries[j].key==e.key)return false;
    }
    return true;
}
size_t encode_state(StorageBuffer& storage_buffer){
    // 12 byte header/checksum + five bytes per active entry. Most recovery
    // records need only a few entries; unused slots never reach flash.
    memcpy(storage_buffer,&compact_version,4);
    storage_buffer[4]=state.early;storage_buffer[5]=state.safe;storage_buffer[6]=state.rescue;
    unsigned count=0;size_t pos=8;
    for(const auto& e:state.entries)if(e.key&&e.strikes){memcpy(storage_buffer+pos,&e.key,4);storage_buffer[pos+4]=e.strikes;pos+=5;++count;}
    storage_buffer[7]=uint8_t(count);
    const uint32_t check=checksum_bytes(storage_buffer,pos);memcpy(storage_buffer+pos,&check,4);
    return pos+4;
}
bool decode_state(size_t size,const StorageBuffer& storage_buffer){
    if(size==sizeof(State))return state.version==version&&state.checksum==checksum()&&valid_state();
    uint32_t tag=0;if(size<4)return false;memcpy(&tag,storage_buffer,4);
    if(tag!=compact_version||size<12)return false;
    const unsigned count=storage_buffer[7];if(count>capacity||size!=12+5*count)return false;
    uint32_t check=0;memcpy(&check,storage_buffer+size-4,4);if(check!=checksum_bytes(storage_buffer,size-4))return false;
    state={};state.version=version;state.early=storage_buffer[4];state.safe=storage_buffer[5];state.rescue=storage_buffer[6];
    for(unsigned i=0;i<count;++i){const size_t pos=8+5*i;memcpy(&state.entries[i].key,storage_buffer+pos,4);state.entries[i].strikes=storage_buffer[pos+4];if(!state.entries[i].key||!state.entries[i].strikes)return false;}
    return valid_state();
}
void* read_target(size_t size,StorageBuffer& storage_buffer){
    if(size==sizeof(State))return &state;
    return size&&size<=sizeof(storage_buffer)?storage_buffer:nullptr;
}
bool storage_result(bool ok,const char* error){saved=ok;storage_error=ok?"None":error;return saved;}
bool persist(){
    StorageBuffer storage_buffer;
    const size_t size=encode_state(storage_buffer);
    const bool empty=size==12&&!state.early&&!state.safe&&!state.rescue;
    // With no decisions left, removing only this key represents normal
    // defaults and reclaims the old blob without allocating a replacement.
#ifdef TWATCH_SIMULATOR
    Preferences p;if(!p.begin("gfr",false))return storage_result(false,"Recovery namespace open failed");
    const bool ok=empty?(!p.isKey("state")||p.remove("state")):p.putBytes("state",storage_buffer,size)==size;
    p.end();return storage_result(ok,"Recovery flash write failed");
#else
    nvs_handle_t h;esp_err_t err=nvs_open("gfr",NVS_READWRITE,&h);
    if(err!=ESP_OK)return storage_result(false,esp_err_to_name(err));
    err=empty?nvs_erase_key(h,"state"):nvs_set_blob(h,"state",storage_buffer,size);
    if(empty&&err==ESP_ERR_NVS_NOT_FOUND)err=ESP_OK;
    if(err==ESP_OK)err=nvs_commit(h);
    nvs_close(h);return storage_result(err==ESP_OK,esp_err_to_name(err));
#endif
}
void load(){
    StorageBuffer storage_buffer;
    state={};state.version=version;storage_result(true,"None");
    size_t size=0;bool found=false,ok=true;const char* error="Invalid recovery record";
#ifdef TWATCH_SIMULATOR
    Preferences p;
    if(!p.begin("gfr",true)){ok=false;error="Recovery namespace open failed";}
    else{
        found=p.isKey("state");if(found){size=p.getBytesLength("state");void* target=read_target(size,storage_buffer);ok=target&&p.getBytes("state",target,size)==size;}
        p.end();
    }
#else
    nvs_handle_t h;esp_err_t err=nvs_open("gfr",NVS_READONLY,&h);
    if(err==ESP_OK){
        err=nvs_get_blob(h,"state",nullptr,&size);found=err==ESP_OK;
        if(found){void* target=read_target(size,storage_buffer);if(target)err=nvs_get_blob(h,"state",target,&size);else err=ESP_ERR_NVS_INVALID_LENGTH;}
        nvs_close(h);
    }
    if(err!=ESP_OK&&(found||err!=ESP_ERR_NVS_NOT_FOUND)){ok=false;error=esp_err_to_name(err);}
#endif
    if(!ok||(found&&!decode_state(size,storage_buffer))){
        // Invalid recovery metadata must not silently allow risky starts.
        state={};state.version=version;state.safe=1;storage_result(false,error);
    }
}
// CrashContext has a fixed 31-character payload. Resolve only an exact
// or uniquely truncated catalog reference; never guess an ambiguous prefix.
const char* catalog_ref(const char* value){
    int id=tool_catalog_index(value);
    if(id>=0)return tool_catalog_entry(id)->reference;
    if(strlen(value)!=sizeof(CrashContext::tool)-1)return nullptr;
    const char* match=nullptr;
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i){
        const char* ref=tool_catalog_entry(i)->reference;
        if(!strncmp(ref,value,sizeof(CrashContext::tool)-1)){
            if(match)return nullptr;match=ref;
        }
    }
    return match;
}
bool active(const CrashContext& c){return c.tool[0]&&c.stage[0]&&strcmp(c.stage,"Idle")&&strcmp(c.stage,"Ready");}
uint32_t suspect(const CrashReport& r){
    // An explicitly identified active storage operation takes precedence over
    // the concurrent UI heartbeat. Shared jobs are not proof of tool fault.
    if(active(r.storage)){
        const auto& c=r.storage;
        if(!strcmp(c.tool,"tool:gps/status")&&!strcmp(c.screen,"GPS assistance"))return hash(op_refs[5]);
        if(!strcmp(c.tool,"tool:gps/map")){
            if(!strcmp(c.screen,"Map car history"))return hash(op_refs[4]);
            if(!strcmp(c.screen,"Map search builder"))return hash(op_refs[3]);
            if(!strcmp(c.screen,"Map index")||!strcmp(c.stage,"Build index"))return hash(op_refs[0]);
            if(!strcmp(c.screen,"Map overlays")||!strcmp(c.stage,"Scan overlay collections"))return hash(op_refs[1]);
            if(!strcmp(c.screen,"Map waypoints")||!strcmp(c.stage,"Load waypoint collections")||
                !strcmp(c.stage,"List saved waypoint groups")||!strcmp(c.stage,"Read waypoint group"))return hash(op_refs[2]);
        }
        if(!strcmp(c.stage,"Execute storage job")){
            // Generic paths are ambiguous unless the UI independently
            // identifies the same catalog owner at the time of reset.
            if(active(r.ui)&&!strcmp(c.tool,r.ui.tool)){const char* ref=catalog_ref(c.tool);if(ref&&!core(ref))return hash(ref);}
            return 0;
        }
        if(const char* ref=catalog_ref(c.tool)){if(!core(ref))return hash(ref);}
        return 0;
    }
    if(active(r.ui)){
        if(!strcmp(r.ui.tool,"tool:gps/map")&&!strcmp(r.ui.screen,"Download Map Data"))return hash(op_refs[7]);
        if(!strcmp(r.ui.tool,"tool:gps/status")&&!strcmp(r.ui.screen,"External GPS Provider"))return hash(op_refs[6]);
        const char* ref=catalog_ref(r.ui.tool);if(ref&&!core(ref))return hash(ref);
    }
    return 0;
}
void strike(uint32_t key){
    if(!key)return;
    int i=slot(key);
    if(i<0){for(unsigned j=0;j<capacity;++j)if(!state.entries[j].key){i=int(j);break;}}
    if(i<0){state.safe=1;return;}
    auto& e=state.entries[i];e.key=key;if(e.strikes<255)++e.strikes;
}
const char* name(uint32_t key){
    for(unsigned i=0;i<ops;++i)if(hash(op_refs[i])==key)return op_names[i];
    for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i)if(hash(tool_catalog_entry(i)->reference)==key)return tool_catalog_entry(i)->label;
    return "Retired tool";
}
const char* operation_owner(unsigned op){
    return (op==unsigned(RecoveryOperation::GpsAssistance)||op==unsigned(RecoveryOperation::GpsExternal))?"tool:gps/status":"tool:gps/map";
}
const char* owner_ref(uint32_t key){
    for(unsigned op=0;op<ops;++op)if(hash(op_refs[op])==key)return operation_owner(op);
    for(unsigned t=0;t<TOOL_CATALOG_COUNT;++t)if(hash(tool_catalog_entry(t)->reference)==key)return tool_catalog_entry(t)->reference;
    return nullptr;
}
void grant_trial(uint32_t key){
    const int i=slot(key);
    if(i>=0&&state.entries[i].strikes){
        trials[i]=true;
        const int id=tool_catalog_index(owner_ref(key));
        if(id>=0)released_shortcuts[id]=true;
    }
}
}
void recovery_boot(bool abnormal,const CrashReport* report,const StartupTraceEntry* interrupted){
    if(startup_trace_active())startup_trace_detail(StartupStage::RecoveryPolicy,millis());
    policy_deferred=abnormal&&report&&report->reason>=4&&report->reason<=7&&interrupted&&interrupted->reset_reason==report->reason&&interrupted->stage==StartupStage::RecoveryPolicy;
    trials.reset();released_shortcuts.reset();errors.store(0);boot_at=millis();stable=false;booted=true;
    if(policy_deferred){
        // Do not automatically re-enter the flash policy path that just
        // reset. Preserve the stored record for an explicit rescue retry.
        state={};state.version=version;state.safe=state.rescue=1;storage_result(false,"Recovery flash access deferred");
        if(startup_trace_active())startup_trace_mode(StartupMode::Rescue);
        publish();return;
    }
    load();
    if(abnormal){
        uint32_t elapsed=0;if(report)elapsed=report->ui.uptime_ms>report->storage.uptime_ms?report->ui.uptime_ms:report->storage.uptime_ms;
        if(elapsed<stable_ms){if(state.early<255)++state.early;}else state.early=0;
        // A crash before startup completes must not wait for three retries.
        // If even a safe startup failed, bypass the normal startup path on
        // the next boot. Unknown early faults during Safe Mode also escalate.
        const bool fatal=report&&report->reason>=4&&report->reason<=7;
        // Unlike the rotating UI breadcrumb, the persistent marker survives
        // Home loading and identifies an incomplete setup/settling pass.
        const bool trace_startup=fatal&&interrupted&&interrupted->reset_reason==report->reason;
        const bool startup=trace_startup||(report&&!strcmp(report->ui.screen,"Startup"));
        const bool was_safe=state.safe||(trace_startup&&(interrupted->mode==StartupMode::Safe||interrupted->mode==StartupMode::Rescue));
        // Prior tool context may be stale during setup. Do not strike a tool
        // that has not been launched in this boot.
        const bool before_first_frame=trace_startup&&startup_stage_before_first_frame(interrupted->stage);
        const uint32_t owner=fatal&&!before_first_frame?suspect(*report):0;
        // A panic in early boot with no attributable tool is already a
        // startup failure, even if a screen load replaced the Startup label.
        if(startup||state.early>=3||(fatal&&!owner&&elapsed<stable_ms))state.safe=1;
        if(was_safe&&(startup||elapsed<stable_ms)){state.safe=1;state.rescue=1;}
        // Power loss and unknown resets cannot establish tool culpability.
        if(fatal)strike(owner);
        // Publish the intended recovery mode in retained memory before the
        // NVS transaction, so a reset there is not mistaken for normal boot.
        if(startup_trace_active()&&state.safe)startup_trace_mode(state.rescue?StartupMode::Rescue:StartupMode::Safe);
        persist();
    }
    publish();
}
void recovery_service(){
    if(!booted||stable||startup_trace_active()||uint32_t(millis()-boot_at)<stable_ms)return;
    stable=true;if(state.early){state.early=0;persist();}
}
bool recovery_tool_allowed(const char* ref){
    ref=canonical_tool_reference(ref);
    if(!ref)return true;
    if(!safe.load()&&!blocked_low.load()&&!blocked_high.load())return true;
    if(core(ref))return true;
    // Safe Mode permits SD diagnostics/manual storage recovery, but never
    // overrides an explicit quarantine or the existing storage guard.
    if(safe.load()&&strcmp(ref,"SD Manager"))return false;
    if(!blocked_low.load()&&!blocked_high.load())return true;
    int i=tool_catalog_index(ref);
    if(i<0)return true;
    return !(i<32?(blocked_low.load()&(1u<<i)):(blocked_high.load()&(1u<<(i-32))));
}
bool recovery_operation_allowed(RecoveryOperation op){
    unsigned i=unsigned(op);return i<ops&&!safe.load()&&!(blocked_ops.load()&(1u<<i));
}
bool recovery_safe_mode(){return safe.load();}
bool recovery_rescue_mode(){return state.rescue!=0;}
bool recovery_retry_startup(){
    if(!state.rescue)return false;
    if(policy_deferred){
        load();
        if(!saved){state.safe=state.rescue=1;publish();return false;}
        state.safe=state.rescue=1;
    }
    state.rescue=0;
    if(!persist()){state.rescue=1;return false;}
    policy_deferred=false;publish();
    return true;
}
bool recovery_saved(){return saved;}
const char* recovery_storage_error(){return storage_error;}
bool recovery_storage_stats(unsigned& used,unsigned& free,unsigned& total){
#ifdef TWATCH_SIMULATOR
    used=free=total=0;return false;
#else
    nvs_stats_t stats{};if(nvs_get_stats(nullptr,&stats)!=ESP_OK)return false;
    used=unsigned(stats.used_entries);free=unsigned(stats.free_entries);total=unsigned(stats.total_entries);return true;
#endif
}
bool recovery_save(){return !policy_deferred&&persist();}
unsigned recovery_count(){unsigned n=0;for(auto& e:state.entries)if(e.key&&e.strikes)++n;return n;}
bool recovery_item(unsigned index,RecoveryItem& out){
    for(unsigned i=0;i<capacity;++i){auto& e=state.entries[i];if(e.key&&e.strikes){if(index--==0){out={e.key,name(e.key),e.strikes,trials[i],nullptr,false};
        for(unsigned op=0;op<ops;++op)if(hash(op_refs[op])==e.key){
            out.operation=true;
            out.owner=operation_owner(op);
            return true;
        }
        for(unsigned t=0;t<TOOL_CATALOG_COUNT;++t)if(hash(tool_catalog_entry(t)->reference)==e.key){
            out.owner=tool_catalog_entry(t)->reference;break;
        }
        return true;}}}return false;
}
bool recovery_retry(uint32_t key,bool exit_safe){
    // A retry is a user-authorized, boot-local grant. NVS availability is
    // irrelevant to it; only a known entry and the startup guard matter.
    const int i=slot(key);if(i<0||!state.entries[i].strikes||state.rescue)return false;
    if(state.safe&&(!exit_safe||!recovery_exit_safe_mode()))return false;
    grant_trial(key);
    // A feature cannot be reached when its owning tool or parent folder is
    // independently quarantined. Grant only the required navigation chain.
    // Each entry remains independently quarantined on the next reset.
    const char* ref=owner_ref(key);
    int id=ref?tool_catalog_index(ref):-1;
    if(id>=0){
        const auto* entry=tool_catalog_entry(unsigned(id));
        grant_trial(hash(entry->reference));
        if(entry->parent)grant_trial(hash(entry->parent));
        released_shortcuts[id]=true;
        if(!strcmp(entry->reference,"tool:gps/map"))crash_maps_retry();
    }
    publish();
    return true;
}
bool recovery_shortcut_requested(unsigned index){return index<TOOL_CATALOG_COUNT&&released_shortcuts[index];}
bool recovery_confirm(uint32_t key){
    int i=slot(key);if(i<0||!trials[i]||state.safe)return false;
    // The explicit user decision is authoritative in RAM. Report persistence
    // separately; Save recovery state can retry the entire updated list.
    state.entries[i]={};trials[i]=false;publish();
    persist();return true;
}
bool recovery_exit_safe_mode(){
    if(policy_deferred)return false;
    if(!state.safe)return true;
    state.safe=0;state.early=0;state.rescue=0;
    if(startup_trace_active())startup_trace_mode(StartupMode::Recovery);
    publish();persist();return true;
}
void recovery_note_error(){auto n=errors.load();while(n!=UINT32_MAX&&!errors.compare_exchange_weak(n,n+1)){}}
uint32_t recovery_error_count(){return errors.load();}
