#pragma once
#include <cstdint>
#include <cstddef>
namespace maps {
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
