#pragma once
#include <stdint.h>

// Single UI-owned, authenticated peripheral connection. Its transport owns
// the stack lease and must detach before releasing it or changing peers. The caller
// must authenticate its application session before opting in; the host also checks bonding/encryption.
enum class BleTraffic : uint8_t { Idle, Routine, Transfer };
enum class BleInterval : uint8_t { Unknown, Performance, Normal, Saving };
struct BleTiming {
    uint16_t minimum, maximum, latency; // intervals in 1.25 ms units
    static BleTiming for_profile(BleInterval profile){
        switch(profile){
            case BleInterval::Performance:return {12,24,0};
            case BleInterval::Normal:return {36,48,0};
            case BleInterval::Saving:return {120,240,2};
            default:return {0,0,0};
        }
    }
    bool matches(uint16_t interval,uint16_t skips) const {
        return interval && interval>=minimum && interval<=maximum && skips<=latency;
    }
};
struct BleLinkStats {
    BleInterval requested=BleInterval::Unknown, applied=BleInterval::Unknown;
    uint16_t interval=0, latency=0;
    bool pending=false;
    uint32_t requests=0, accepted=0, failures=0, timeouts=0, retry_ms=0;
};
struct BleLinkPolicy {
    BleLinkStats stats;
    BleTraffic traffic=BleTraffic::Routine;
    BleInterval sent=BleInterval::Unknown;
    uint32_t last_use=0, started=0, failed_at=0;
    uint8_t errors=0;
    void reset(uint32_t now){
        traffic=BleTraffic::Routine;last_use=now;errors=0;
        stats.applied=stats.requested=sent=BleInterval::Unknown;
        stats.pending=false;stats.interval=stats.latency=0;stats.retry_ms=0;
    }
    void activity(BleTraffic next,uint32_t now){
        if(next!=BleTraffic::Idle || traffic!=next)last_use=now;
        traffic=next;
    }
    void finish(uint32_t now,bool ok,uint16_t interval=0,uint16_t latency=0){
        if(!stats.pending)return;
        stats.pending=false;
        if(ok){
            stats.interval=interval;stats.latency=latency;
            stats.applied=BleInterval::Unknown;
        }
        if(ok && BleTiming::for_profile(sent).matches(interval,latency)){
            stats.applied=sent;++stats.accepted;errors=0;
        }else{
            ++stats.failures;
            if(sent==stats.requested){++errors;failed_at=now;}
        }
    }
    // An in-flight change must complete before a different request. A peer
    // refusal leaves data flowing at the previously negotiated timing.
    bool poll(uint32_t now,bool saving,bool competing){
        const auto target=traffic==BleTraffic::Transfer || competing ? BleInterval::Performance :
            saving && traffic==BleTraffic::Idle && uint32_t(now-last_use)>=5000 ?
            BleInterval::Saving : BleInterval::Normal;
        if(target!=stats.requested){stats.requested=target;errors=0;stats.retry_ms=0;}
        if(stats.pending){
            if(uint32_t(now-started)<8000)return false;
            ++stats.timeouts;
            stats.interval=stats.latency=0;
            stats.applied=BleInterval::Unknown;
            finish(now,false);
        }
        if(target==stats.applied || errors>=3)return false;
        if(errors){
            const uint32_t delay=errors==1?5000:30000;
            const uint32_t age=now-failed_at;
            stats.retry_ms=age<delay?delay-age:0;
            if(stats.retry_ms)return false;
        }
        sent=target;started=now;stats.pending=true;++stats.requests;
        return true;
    }
};

uint32_t ble_link_attach(uint16_t handle);
bool ble_link_activity(uint32_t token,BleTraffic traffic);
void ble_link_detach(uint32_t token);
void ble_link_reset();
bool ble_link_active();
bool ble_link_matches(uint32_t token);
bool ble_link_idle();
bool ble_link_transferring();
void ble_link_tick(uint32_t now,bool saving);
BleLinkStats ble_link_stats();
const char* ble_interval_name(BleInterval profile);
// BT callback only publishes a bounded completion. Never logs peer data.
void ble_link_result(uint16_t handle,bool ok,uint16_t interval,uint16_t latency);
