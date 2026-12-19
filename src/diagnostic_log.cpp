#include "diagnostic_log.h"
#include "fault_recovery.h"
#include "startup_trace.h"
#include "sd_folders.h"
#include <cstdio>
#include "memory_manager.h"
#include <Arduino.h>
#include <Preferences.h>
#include <atomic>
#include <mutex>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_system.h>
#endif

namespace diaglog {
namespace {
constexpr uint32_t flush_interval=300000;
struct Config {
    uint32_t schema;
    Level levels[Sources+1];
};
struct Journal {
    uint32_t schema;
    unsigned count;
    Record rows[Retained];
};
struct Buffer {
    Record rows[Capacity];
    Journal journal, staging;
    unsigned next, count;
    uint32_t seq, session, overwritten;
    bool dirty, failed;
};
static_assert(sizeof(Buffer)<=3200,"Review Diagnostics PSRAM budget");
Buffer* buffer=nullptr;
std::mutex mutex;
std::atomic<bool> ready{false};
std::atomic<uint32_t> dropped{0};
std::atomic<Level> levels[Sources+1];
uint32_t last_attempt;
#ifdef TWATCH_SIMULATOR
// Workers never call into LVGL, including its mock millis() implementation.
std::atomic<uint32_t> sim_ms{0};
uint32_t timestamp(){return sim_ms.load();}
#else
uint32_t timestamp(){return millis();}
#endif
bool attempted;
uint32_t schema(){
    // Reject old slot numbers if the registry is reordered.
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<Sources;++i){
        const char* p=i>=Storage?name(i):tool_catalog_entry(i)->reference;
        do {hash=(hash^uint8_t(*p))*16777619u;} while(*p++);
    }
    return hash^1u;
}
void append(Buffer& b,const Record& row){
    b.rows[b.next]=row;
    b.next=(b.next+1)%Capacity;
    if(b.count<Capacity)++b.count;
    else ++b.overwritten;
}
bool save(const char* key,const void* data,size_t size){
    Preferences prefs;
    if(!prefs.begin("diaglog",false))return false;
    bool ok=prefs.putBytes(key,data,size)==size;
    prefs.end();
    return ok;
}
}
const char* name(unsigned source){
    if(source==Storage)return "Storage";
    if(source==Tools)return "Tools Manager";
    if(source==Addons)return "Add-on Manager";
    auto* entry=tool_catalog_entry(source);
    return entry?entry->label:"Global";
}
const char* level_name(Level level){
    static const char* const names[]={"Off","Fatal","Error","Warning","Info","Debug","Inherit"};
    return level<=Level::Inherit?names[unsigned(level)]:"Invalid";
}
const char* message(Event event){
    static const char* const messages[]={
        "Tool opened","Storage job","Storage job cancelled","SD operation","Panel request",
        "Tile ready","Invalid tile","GPS lease acquired","Radio mode saved","Vault auto-locked",
        "UI stall","Tile submission rejected","Screen loaded","Abnormal restart detected",
        "Initialize from watch","Initialize from Panel","Initialize at startup","Initialize on remount",
        "Initialize after format","Repair Maps folders","Submitting initialization","Folder worker started",
        "Maintenance busy","Recovery guard unavailable","Request allocation failed","Initialization rejected",
        "Initialization cancelled","Folders verified","Folder initialization failed",
        "Folder verified","Folder created","File blocks folder","Create failed","Directory verification failed",
        "SD single write","SD multi write","Test file open failed","Test write incomplete",
        "Test readback mismatch","Test cleanup failed",
        "mkdir FR_DISK_ERR (1)","mkdir FR_INT_ERR (2)","mkdir FR_NOT_READY (3)",
        "mkdir FR_NO_FILE (4)","mkdir FR_NO_PATH (5)","mkdir FR_INVALID_NAME (6)",
        "mkdir FR_DENIED (7)","mkdir FR_EXIST (8)","mkdir FR_INVALID_OBJECT (9)",
        "mkdir FR_WRITE_PROTECTED (10)","mkdir FR_INVALID_DRIVE (11)","mkdir FR_NOT_ENABLED (12)",
        "mkdir FR_NO_FILESYSTEM (13)","mkdir FR_MKFS_ABORTED (14)","mkdir FR_TIMEOUT (15)",
        "mkdir FR_LOCKED (16)","mkdir FR_NOT_ENOUGH_CORE (17)","mkdir FR_TOO_MANY_OPEN_FILES (18)",
        "mkdir FR_INVALID_PARAMETER (19)",
        "Upload HTTPS receive","Upload receive interrupted","Upload queue wait",
        "Upload SD write","Upload sync and verify","Upload checkpoint",
        "Upload frame failed","Upload recovered","Panel idle pause","Panel resumed",
        "Map index build","Map directory lookup","Map tile read","Map tile inflate",
        "Map tile render","Map lower zoom fallback","Map tile sample failed",
        "Map first visible tile","Map viewport filled",
        "RG2 route calculated","RG2 routing limit","RG2 graph invalid","RG2 unavailable or no route",
        "Map tile decode/render failed","Map tile missing","Map tile retry","Map visible gap recheck","Map file skipped (unrecognized, invalid or unavailable)"
    };
    static_assert(sizeof(messages)/sizeof(*messages)==unsigned(Event::Count),"Missing diagnostic message");
    return event<Event::Count?messages[unsigned(event)]:"Unknown";
}
static bool write_fault(Event e){return e==Event::SdSingleWrite||e==Event::SdMultiWrite;}
static bool tile_zoom(Event e){
    return e==Event::MapDecodeFailed||e==Event::MapTileMissing||e==Event::MapTileRetry||e==Event::MapGapRecheck||
           e==Event::InvalidTile||e==Event::MapParent;
}
static bool valid_detail(Event e,uint8_t id){
    if(e==Event::MapFileSkipped)return id<=5;
    if(tile_zoom(e))return id<=19;
    return write_fault(e)?(id<=33||id==0xff):id<=sd_folders::count;
}
const char* describe(const Record& row,char* text,size_t size){
    if(row.event==Event::MapFileSkipped){
        const char* const reasons[]={"unspecified","unknown format/version","invalid data","unavailable","unauthorized dataset location/name","unsupported format/limit"};
        const unsigned id=row.detail_id;
        snprintf(text,size,"Map file skipped: %s",id<sizeof(reasons)/sizeof(*reasons)?reasons[id]:reasons[0]);return text;
    }
    if(tile_zoom(row.event)&&row.detail_id){
        snprintf(text,size,"%s (z%u)",message(row.event),unsigned(row.detail_id-1));
        return text;
    }
    if(write_fault(row.event)){
        const char* why=row.detail_id==32?"response timeout":row.detail_id==33?"busy timeout":
            row.detail_id==0xff?"no token captured":row.detail_id==5?"failed after acceptance":
            row.detail_id==11?"CRC rejected":row.detail_id==13?"write rejected":"unexpected response";
        if(row.detail_id<=31)snprintf(text,size,"%s: %s (0x%02X)",message(row.event),why,unsigned(row.detail_id));
        else snprintf(text,size,"%s: %s",message(row.event),why);
        return text;
    }
    if(!row.detail_id)return message(row.event);
    snprintf(text,size,"%s: %s",message(row.event),sd_folders::path(row.detail_id));
    return text;
}
void init(){
    // UI startup, before telemetry starts. Only simulator reboots reuse this allocation.
#ifndef TWATCH_SIMULATOR
    if(ready)return;
#endif
    // Optional log history must not repeat a startup fault on the next boot.
    if(startup_trace_previous_fault_at(StartupStage::ToolLogLoad))return;
    if(startup_trace_active())startup_trace_detail(StartupStage::ToolLogLoad,millis());
    ready=false;
    if(!buffer){
        void* mem=tw_memory::allocate(MemoryOwner::Diagnostics,sizeof(Buffer));
        if(!mem)return;
        buffer=new(mem) Buffer{};
    }
    auto& b=*buffer;
    b.next=b.count=b.overwritten=b.seq=0;
    b.dirty=b.failed=attempted=false;
    dropped=0;
#ifdef TWATCH_SIMULATOR
    ++b.session;
    sim_ms=millis();
#else
    b.session=esp_random();
#endif
    Config config{};
    auto& j=b.journal;
    j.count=0;
    const uint32_t version=schema();
    Preferences prefs;
    bool settings=false,history=false;
    if(prefs.begin("diaglog",true)){
        settings=prefs.isKey("levels") && prefs.getBytes("levels",&config,sizeof(config))==sizeof(config)
                 && config.schema==version && config.levels[Global]<=Level::Debug;
        history=prefs.isKey("history") && prefs.getBytes("history",&j,sizeof(j))==sizeof(j)
                && j.schema==version && j.count<=Retained;
        prefs.end();
    }
    for(unsigned i=0;i<=Global;++i)
        levels[i]=settings && config.levels[i]<=Level::Inherit?config.levels[i]:
                  (i==Global?Level::Warning:Level::Inherit);
    if(history)for(unsigned i=0;i<j.count;++i){
        auto& r=j.rows[i];
        if(r.source>=Sources || !valid_detail(r.event,r.detail_id) || r.level<Level::Fatal || r.level>Level::Error || r.event>=Event::Count){
            history=false;
            break;
        }
    }
    if(!history)j.count=0;
    j.schema=version;
    for(unsigned i=0;i<j.count;++i){
        j.rows[i].seq=++b.seq;
        append(b,j.rows[i]);
    }
    ready=true;
}
Level setting(unsigned source){
    return source<=Global && ready?levels[source].load():Level::Off;
}
bool configure(unsigned source,Level level){
    // Both watch and authenticated Panel dispatch run on the single UI owner.
    if(!ready || source>Global || level>(source==Global?Level::Debug:Level::Inherit))return false;
    if(setting(source)==level)return true;
    Config config{};
    config.schema=schema();
    for(unsigned i=0;i<=Global;++i)config.levels[i]=setting(i);
    config.levels[source]=level;
    if(!save("levels",&config,sizeof(config)))return false;
    levels[source]=level;
    return true;
}
bool enabled(unsigned source,Level level){
    if(source>=Sources || level<Level::Fatal || level>Level::Debug || !ready)return false;
    Level ceiling=levels[source].load();
    if(ceiling==Level::Inherit)ceiling=levels[Global].load();
    return level<=ceiling;
}
void write(unsigned source,Level level,Event event,uint32_t duration,uint8_t detail_id){
    if(!enabled(source,level)||event>=Event::Count||!valid_detail(event,detail_id))return;
    std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);
    if(!lock){++dropped;return;}
    auto& b=*buffer;
    if(!++b.seq)++b.seq;
    Record r{b.seq,b.session,timestamp(),duration,uint8_t(source),detail_id,level,event};
    append(b,r);
    if(level<=Level::Error){
        if(event!=Event::AbnormalBoot)recovery_note_error();
        auto& j=b.journal;
        if(j.count==Retained){
            memmove(j.rows,j.rows+1,(Retained-1)*sizeof(Record));
            --j.count;
        }
        j.rows[j.count++]=r;
        b.dirty=true;
    }
}
void persistence_unavailable(){
    if(!ready)return;
    std::lock_guard<std::mutex> lock(mutex);
    buffer->failed=true;
}
void service(){
    // Single telemetry consumer. Never hold the producer lock during flash I/O.
    if(!ready||startup_trace_active())return;
    uint32_t now=millis();
#ifdef TWATCH_SIMULATOR
    sim_ms=now;
#endif
    if(attempted && now-last_attempt<flush_interval)return;
    auto& b=*buffer;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(!b.dirty)return;
        b.staging=b.journal;
        b.dirty=false;
    }
    attempted=true;
    last_attempt=now;
    bool ok=save("history",&b.staging,sizeof(Journal));
    std::lock_guard<std::mutex> lock(mutex);
    b.failed=!ok;
    if(!ok)b.dirty=true;
}
Status status(){
    if(!ready)return {};
    std::lock_guard<std::mutex> lock(mutex);
    auto& b=*buffer;
    return {b.session,b.overwritten,dropped.load(),b.count,true,b.dirty,b.failed};
}
unsigned read(Record* out,unsigned limit,uint32_t before,unsigned source,Level through){
    if(!out || !ready)return 0;
    std::lock_guard<std::mutex> lock(mutex);
    auto& b=*buffer;
    unsigned n=0;
    for(unsigned i=0;i<b.count && n<limit;++i){
        const auto& r=b.rows[(b.next+Capacity-1-i)%Capacity];
        if(before && int32_t(r.seq-before)>=0)continue;
        if((source==Global || source==r.source) && r.level<=through)out[n++]=r;
    }
    return n;
}
}
