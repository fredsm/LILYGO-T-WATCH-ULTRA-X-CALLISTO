#pragma once
#include <stddef.h>
#include <stdint.h>
#include <atomic>
#include <esp_heap_caps.h>
#ifndef TWATCH_SIMULATOR
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

// Ownership tags are stable, bounded and require no heap allocations.
#define TW_MEMORY_OWNERS(X) \
 X(Other,"Other") X(EvilTwin,"Evil Twin") \
 X(CounterTail,"Counter Tail") X(Meta,"Meta") X(ADSB,"ADS-B") \
 X(Tracker,"Tracker reputation") X(EvilPortal,"Portal") X(BTAnalyze,"BT Analyzer") \
 X(WiFi,"WiFi") X(Messages,"Custom messages") X(Waterfall,"Waterfall") \
 X(Scanner,"Scanner") X(BLEAudit,"BLE Audit") X(Wardriver,"Wardriver") \
 X(Mesh,"Meshtastic") X(ESPNow,"ESP-NOW") X(Pager,"Pager") X(ThreatRadar,"Threat Radar") \
 X(Camera,"Cameras") X(PortScan,"Port Scanner") X(PingSweep,"Ping Sweep") \
 X(Addon,"Add-on buffers") X(Lua,"Lua VM") X(Storage,"Storage") X(CameraAudit,"Camera Audit") \
 X(Weather,"Weather") X(TimeSync,"Time sync") X(Voice,"Voice") X(Mic,"Mic recorder") \
 X(WakeWord,"Wake word") X(Layout,"Layout download") X(Catalog,"Add-on catalog") \
 X(Vault,"Vault working data") X(VaultUI,"Vault UI") X(VaultAudit,"Vault access history") X(Encryption,"Encryption") X(NFC,"NFC working data") X(Keyboard,"Keyboard sessions") X(Diagnostics,"Diagnostics") X(Panel,"Web Panel") X(ApiClient,"API client") X(ToolArt,"Tool artwork cache") X(Maps,"Maps network") X(TrackLive,"Live track") X(GpsAssist,"GPS assistance") X(GpsExternal,"External GPS") X(Bluetooth,"Bluetooth host")
enum class MemoryOwner : uint8_t {
#define X(id,label) id,
 TW_MEMORY_OWNERS(X)
#undef X
 Count
};
struct MemoryOwnerStats { uint32_t bytes, peak, failures, stack, min_stack_free; };
namespace tw_memory {
struct Counter { std::atomic<uint32_t> bytes{0}, peak{0}, failures{0}, stack{0}, min_stack_free{UINT32_MAX}; };
inline Counter* counters(){ static Counter values[static_cast<unsigned>(MemoryOwner::Count)]; return values; }
inline Counter& counter(MemoryOwner owner){ return counters()[static_cast<unsigned>(owner)]; }
inline const char* name(MemoryOwner owner){
    switch(owner){
#define X(id,label) case MemoryOwner::id: return label;
    TW_MEMORY_OWNERS(X)
#undef X
    default:return "?";
    }
}
inline void change(MemoryOwner owner,size_t before,size_t after){
    auto& c=counter(owner);
    if(after>=before){
        uint32_t value=c.bytes.fetch_add(uint32_t(after-before))+uint32_t(after-before);
        uint32_t peak=c.peak.load();
        while(value>peak&&!c.peak.compare_exchange_weak(peak,value)){}
    }else c.bytes.fetch_sub(uint32_t(before-after));
}
// Task entry/exit accounting: reserved stack size, not measured high-water
// usage. FreeRTOS reclaims a self-deleting task on its idle task afterward.
inline void stack_enter(MemoryOwner owner,uint32_t bytes){counter(owner).stack.fetch_add(bytes);}
inline void record_stack_headroom(MemoryOwner owner,uint32_t free_bytes){
    auto& value=counter(owner).min_stack_free;uint32_t prior=value.load();
    while(free_bytes<prior&&!value.compare_exchange_weak(prior,free_bytes)){}
}
inline void stack_leave(MemoryOwner owner,uint32_t bytes){
#ifndef TWATCH_SIMULATOR
    // ESP-IDF reports unused stack bytes (not upstream FreeRTOS words).
    record_stack_headroom(owner,uxTaskGetStackHighWaterMark(nullptr));
#endif
    counter(owner).stack.fetch_sub(bytes);
}
inline void failed(MemoryOwner owner){counter(owner).failures.fetch_add(1);}
inline MemoryOwnerStats stats(MemoryOwner owner){
    auto& c=counter(owner);return {c.bytes.load(),c.peak.load(),c.failures.load(),c.stack.load(),c.min_stack_free.load()};
}
// PSRAM only: never silently fall back to the radio's internal heap.
inline void* allocate(MemoryOwner owner,size_t bytes){
    if(!bytes || bytes>UINT32_MAX){failed(owner);return nullptr;}
    auto* p=heap_caps_calloc(1,bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(p)change(owner,0,bytes);else failed(owner);
    return p;
}
inline void release(MemoryOwner owner,void* p,size_t bytes){
    if(p){heap_caps_free(p);change(owner,bytes,0);}
}
constexpr size_t radio_block=40*1024;
#ifndef TWATCH_SIMULATOR
inline size_t largest_internal(){return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
inline bool radio_ready(){return largest_internal()>=radio_block;}
// Admission for optional, non-radio work when both controllers are off.
// It preserves a contiguous block large enough for BLE after a stack is
// allocated. It is a policy check, not a physical heap reservation.
inline bool optional_stack_ready(size_t bytes,bool radios_idle){
    if(!radios_idle)return largest_internal()>=bytes;
    return bytes<=SIZE_MAX-radio_block && largest_internal()>=radio_block+bytes &&
           heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)>=radio_block+bytes;
}
#else
inline bool radio_ready(){return true;}
inline bool optional_stack_ready(size_t,bool){return true;}
#endif
}
