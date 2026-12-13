#include "diagnostic_log.h"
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
        "Folder verified","Folder created","File blocks folder","Create failed","Directory verification failed"
    };
    static_assert(sizeof(messages)/sizeof(*messages)==unsigned(Event::Count),"Missing diagnostic message");
    return event<Event::Count?messages[unsigned(event)]:"Unknown";
}
const char* describe(const Record& row,char* text,size_t size){
    if(!row.folder_id)return message(row.event);
    snprintf(text,size,"%s: %s",message(row.event),sd_folders::path(row.folder_id));
    return text;
}
void init(){
    // UI startup, before telemetry starts. Only simulator reboots reuse this allocation.
#ifndef TWATCH_SIMULATOR
    if(ready)return;
#endif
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
        if(r.source>=Sources || r.folder_id>sd_folders::count || r.level<Level::Fatal || r.level>Level::Error || r.event>=Event::Count){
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
void write(unsigned source,Level level,Event event,uint32_t duration,uint8_t folder_id){
    if(!enabled(source,level)||event>=Event::Count||folder_id>sd_folders::count)return;
    std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);
    if(!lock){++dropped;return;}
    auto& b=*buffer;
    if(!++b.seq)++b.seq;
    Record r{b.seq,b.session,timestamp(),duration,uint8_t(source),folder_id,level,event};
    append(b,r);
    if(level<=Level::Error){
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
    if(!ready)return;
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
