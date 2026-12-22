#pragma once
#include "ble_smart_link_protocol.h"
#include <cstring>

namespace smart_link {
// Android exposes a stream; do not equate socket read/write or SDU boundaries
// with application record boundaries. Stage 3A-C tests ordered echo records.
class CocStream {
public:
    void begin(uint16_t limit){*this={};limit_=limit<=max_frame_bytes?limit:0;}
    bool append(const uint8_t* bytes,size_t n){
        if(!limit_||!bytes||!n||n>coc_mtu||ready()||n>sizeof(buffer_)-used_)return false;
        memcpy(buffer_+used_,bytes,n);used_+=uint16_t(n);
        if(used_>=coc_header_bytes){
            const auto id=le16(buffer_),size=le16(buffer_+2);
            if(!id||id<=last_id_||!size||size>limit_||used_>coc_header_bytes+size)return false;
            total_=uint16_t(coc_header_bytes+size);
        }
        return true;
    }
    bool ready()const{return total_&&used_==total_;}
    bool partial()const{return used_!=0;}
    uint16_t payload_size()const{return ready()?uint16_t(total_-coc_header_bytes):0;}
    const uint8_t* next(size_t max,size_t& n)const{
        if(!ready()||!max){n=0;return nullptr;}
        const size_t remaining=total_-sent_;n=remaining<max?remaining:max;return buffer_+sent_;
    }
    bool sent(size_t n){
        if(!ready()||!n||n>size_t(total_-sent_))return false;
        sent_+=uint16_t(n);
        if(sent_==total_){last_id_=le16(buffer_);memset(buffer_,0,total_);used_=total_=sent_=0;}
        return true;
    }
private:
    uint16_t limit_=0,used_=0,total_=0,sent_=0,last_id_=0;
    uint8_t buffer_[coc_header_bytes+max_frame_bytes]{};
};
enum class CocState:uint8_t { Disabled, Idle, Armed, Opening, Connected, Closed, Fault };
enum class CocFault:uint8_t { None, Protocol, Security, Buffer, Send, Timeout, Closed, Parameters };
struct CocStats {
    CocState state=CocState::Disabled;
    CocFault fault=CocFault::None;
    uint16_t peer_mtu=0;
    uint32_t rx_frames=0,tx_frames=0,rx_bytes=0,tx_bytes=0,stalls=0,denied=0;
};
}

// UI owns registration/cleanup; the host confirmation callback arms the
// admission gate. Native channel pointers, stream and mbufs stay on the host.
using SmartCocAuthorized=bool(*)(uint16_t);
bool smart_coc_register(SmartCocAuthorized authorized);
bool smart_coc_available();
bool smart_coc_arm(uint16_t handle,uint16_t frame_limit);
bool smart_coc_unopened(); // disarm only if no connection was accepted
void smart_coc_release(); // AFTER cooperative host quiescence
smart_link::CocStats smart_coc_stats();
bool smart_coc_timed_out(uint32_t now);
#ifdef TWATCH_SIMULATOR
bool smart_coc_sim_connect(uint16_t handle,uint16_t peer_mtu=smart_link::coc_mtu);
bool smart_coc_sim_receive(uint16_t handle,const uint8_t* bytes,size_t n);
bool smart_coc_sim_take_tx(uint8_t* out,size_t capacity,size_t& n);
void smart_coc_sim_credit(bool available);
void smart_coc_sim_disconnect();
void smart_coc_sim_fail_register(bool fail);
void smart_coc_sim_fail_send(bool fail);
#endif
