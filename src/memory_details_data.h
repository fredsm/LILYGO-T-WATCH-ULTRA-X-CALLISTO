#pragma once
#include "memory_manager.h"

// Samples of the data-capable internal heap and external PSRAM heap.
// Static linked memory is reported separately: it is not part of used heap.
namespace memory_details {
constexpr unsigned owner_count=static_cast<unsigned>(MemoryOwner::Count);
struct Region {
    uint32_t capacity=0,used=0,free=0,largest=0,minimum=0;
};
struct Sample {
    Region internal,external;
    uint32_t uptime=0;
    uint8_t controls=0;
    MemoryOwnerStats owners[owner_count]{};
};
inline uint32_t remainder(uint32_t total,uint32_t attributed){return total>attributed?total-attributed:0;}
inline unsigned fragmentation(const Region& r){
    if(!r.free)return 0; // no free space is exhaustion, not fragmentation
    return unsigned(uint64_t(remainder(r.free,r.largest))*100/r.free);
}
inline int32_t delta(uint32_t current,uint32_t before){return int32_t(int64_t(current)-int64_t(before));}
inline uint32_t tracked_stack(const Sample& s){
    uint32_t sum=0;for(const auto& o:s.owners)sum+=o.stack;return sum;
}
inline uint32_t tracked_psram(const Sample& s){
    uint32_t sum=0;for(const auto& o:s.owners)sum+=o.bytes;return sum;
}
}
