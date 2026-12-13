#pragma once
#include <atomic>
#include <stdint.h>

// UI owns start/extension. HTTPS and UI can both record authenticated activity.
// A newer timestamp from the other task must never look like a huge idle age.
class PanelSessionClock {
    std::atomic<uint32_t> deadline{0}, last{0};
    uint32_t idle_ms=0;
public:
    void start(uint32_t now,uint32_t minutes,uint32_t idle_minutes){
        idle_ms=idle_minutes*60000u;
        last.store(now);
        deadline.store(now+minutes*60000u);
    }
    uint32_t remaining(uint32_t now)const{
        const int32_t delta=int32_t(deadline.load()-now);
        return delta>0?uint32_t(delta):0;
    }
    uint32_t idle(uint32_t now)const{
        const int32_t age=int32_t(now-last.load());
        if(age<=0)return idle_ms;
        return uint32_t(age)>=idle_ms?0:idle_ms-uint32_t(age);
    }
    bool activity(uint32_t now){
        if(!remaining(now))return false;
        uint32_t prev=last.load();
        while(int32_t(now-prev)>0){
            if(now-prev>=idle_ms)return false;
            if(last.compare_exchange_weak(prev,now))break;
        }
        return true;
    }
    bool resume(uint32_t now){
        if(!remaining(now)||idle(now))return false;
        last.store(now);
        return true;
    }
    bool extend(uint32_t now,bool local=false){
        constexpr uint32_t extra=30u*60000u;
        if(!remaining(now)||(!local&&!activity(now))||remaining(now)>INT32_MAX-extra)return false;
        deadline.fetch_add(extra);
        return true;
    }
};
