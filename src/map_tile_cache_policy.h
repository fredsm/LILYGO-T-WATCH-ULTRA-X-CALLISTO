#pragma once
#include <cstdint>
#include <cstddef>
namespace maps {
// A completed local miss can be transient. Give a stationary incomplete view
// two more attempts without continuously polling the card for sparse data.
struct GapRecovery {
    uint32_t failed_at=0;
    uint8_t attempts=0;
    bool due(uint32_t now)const{
        return attempts<2&&uint32_t(now-failed_at)>=(attempts?6000u:2000u);
    }
};
// Map new viewport entries to stable image slots. Retain matching keys
// (including repeated world copies at z0) before reusing vacated slots.
template<class View,size_t N>
inline void retain_view_slots(const View (&old)[N],const View (&target)[N],unsigned (&slot)[N]){
    bool used[N]{};
    for(size_t i=0;i<N;++i){
        slot[i]=N;if(!target[i].valid)continue;
        int best=-1,distance=0;
        for(size_t j=0;j<N;++j){
            if(used[j]||!old[j].valid||old[j].key!=target[i].key)continue;
            int dx=old[j].x-target[i].x,dy=old[j].y-target[i].y,d=dx*dx+dy*dy;
            if(best<0||d<distance){best=int(j);distance=d;}
        }
        if(best>=0){slot[i]=unsigned(best);used[best]=true;}
    }
    for(size_t i=0;i<N;++i)if(slot[i]==N)
        for(size_t j=0;j<N;++j)if(!used[j]){slot[i]=unsigned(j);used[j]=true;break;}
}
struct CacheRecord { bool used=false;unsigned pins=0;uint32_t last_used=0; };
// Trim only occupied, unpinned entries. Never evict a tile used by LVGL.
inline int pressure_candidate(const CacheRecord* entries,size_t count,uint32_t now){
    int best=-1;uint32_t age=0;
    for(size_t i=0;i<count;++i){
        const auto& e=entries[i];if(!e.used||e.pins)continue;
        const uint32_t a=now-e.last_used;
        if(best<0||a>age){best=int(i);age=a;}
    }
    return best;
}
// Empty slots first; otherwise oldest unpinned entry. Wrap-safe age.
inline int eviction_candidate(const CacheRecord* entries,size_t count,uint32_t now){
    int best=-1;uint32_t age=0;
    for(size_t i=0;i<count;++i){
        const auto& e=entries[i];
        if(!e.used)return int(i);
        if(e.pins)continue;
        const uint32_t a=now-e.last_used;
        if(best<0||a>age){best=int(i);age=a;}
    }
    return best;
}
}
