#pragma once
#include <stdint.h>

// Session history only. Two flat arrays, no clock dependencies, heap or writes.
template<unsigned N> class RecentToolsUsage {
    static_assert(N<=255,"Recent tool IDs must fit in uint8_t");
    uint16_t counts[N]{};
    uint32_t stamps[N]{};
    uint32_t sequence=0;
public:
    struct Selection {
        uint8_t recent[6]{}, frequent[6]{};
        unsigned recent_count=0,frequent_count=0;
    };
    void record(unsigned id){
        if(id>=N)return;
        if(counts[id]!=UINT16_MAX)++counts[id];
        stamps[id]=++sequence;
    }
    void clear(unsigned id){if(id<N){counts[id]=0;stamps[id]=0;}}
    unsigned count(unsigned id)const{return id<N?counts[id]:0;}
    uint32_t stamp(unsigned id)const{return id<N?stamps[id]:0;}
    template<class Available> Selection select(Available available)const{
        Selection out;bool used[N]{};
        for(unsigned section=0;section<2;++section){
            auto* list=section?out.frequent:out.recent;
            auto& size=section?out.frequent_count:out.recent_count;
            for(;size<6;++size){
                unsigned best=N;
                for(unsigned i=0;i<N;++i){
                    if(used[i]||!counts[i]||!available(i))continue;
                    if(best==N||(!section&&stamps[i]>stamps[best])||
                       (section&&(counts[i]>counts[best]||(counts[i]==counts[best]&&stamps[i]>stamps[best]))))best=i;
                }
                if(best==N)break;
                list[size]=uint8_t(best);used[best]=true;
            }
        }
        return out;
    }
};
