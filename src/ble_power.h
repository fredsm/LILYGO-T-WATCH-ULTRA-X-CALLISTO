#pragma once
#include <stdint.h>

// UI-owned policy. An idle controller is retained in On. Only a peripheral
// that explicitly implements slower advertising may change GAP parameters.
struct BlePowerPolicy {
    static constexpr uint32_t grace_ms=5000;
    bool demand=false, cooling=false, idle=false;
    uint32_t released=0, entries=0, restores=0;
    uint32_t remaining(uint32_t now) const {
        const uint32_t age=now-released;
        return cooling && age<grace_ms ? grace_ms-age : 0;
    }
    void update(uint32_t now,bool powered,bool busy,bool request){
        if(!powered)cooling=false;
        else if(demand && !busy){released=now;cooling=true;}
        else if(busy || !remaining(now))cooling=false;
        demand=powered && busy;
        bool next=powered && request && !busy && !cooling;
        if(next!=idle){if(next)++entries;else ++restores;}
        idle=next;
    }
};

// GAP callbacks publish completions. The UI issues one stop/start at a
// time. A failed change falls back to fast advertising, never drops a link.
struct BleAdvertising {
    enum Action : uint8_t { None, Stop, Fast, Slow, Abort };
    enum Event : uint8_t { NoEvent, Started, Stopped, Error, Linked, Disconnected };
    Action pending=None;
    bool active=false, slow=false, linked=false, fallback=false;
    uint32_t sent=0, failed_at=0, failures=0, reductions=0;
    Action step(uint32_t now,bool idle,Event event){
        if(event==Linked || event==Disconnected){
            linked=event==Linked;
            pending=None;active=slow=false;
            idle=false;
        }
        if(linked)return None;
        if(event==Started && (pending==Fast || pending==Slow || (!active && pending==None))){
            active=true;slow=pending==Slow;pending=None;
            if(slow)++reductions;
        }else if(event==Stopped && pending==Stop){
            active=slow=false;pending=None;
        }else if(event==Error && pending!=None){
            ++failures;
            if(pending==Fast)return Abort;
            fallback=true;failed_at=now;pending=None;
        }
        if(pending!=None){
            if(uint32_t(now-sent)<8000)return None;
            ++failures;
            return Abort;
        }
        // A rejected stop while waking should retry the restore sooner.
        if(fallback && uint32_t(now-failed_at)>=(slow && !idle?1000u:30000u))fallback=false;
        if(fallback && active)return None;
        const bool target=idle && !fallback;
        if(active && slow==target)return None;
        sent=now;
        pending=active?Stop:target?Slow:Fast;
        return pending;
    }
};
