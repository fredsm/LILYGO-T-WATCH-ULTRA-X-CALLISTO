#pragma once
#include "ble_smart_link_protocol.h"
#include <cstring>

namespace smart_link {
// Incremental bounded stream parser. An SDU may split a header or contain
// the end of one record and the start of another. The host retains its tail
// until the UI has taken the complete record.
class CocRx {
public:
    void begin(uint16_t limit){*this={};limit_=limit;}
    bool append(const uint8_t* bytes,size_t n,size_t& consumed){
        consumed=0;
        if(!limit_||!bytes||!n||ready())return false;
        while(consumed<n&&!ready()){
            const size_t target=used_<coc_header_bytes?coc_header_bytes:total_;
            const size_t amount=(n-consumed<target-used_)?n-consumed:target-used_;
            memcpy(buffer_+used_,bytes+consumed,amount);used_+=uint16_t(amount);consumed+=amount;
            if(used_==coc_header_bytes){
                const auto id=le16(buffer_),size=le16(buffer_+2);
                if(!id||id<=last_id_||!size||size>limit_)return false;
                total_=uint16_t(coc_header_bytes+size);
            }
        }
        return true;
    }
    bool ready()const{return total_&&used_==total_;}
    bool partial()const{return used_!=0;}
    uint16_t payload_size()const{return ready()?uint16_t(total_-coc_header_bytes):0;}
    void copy(Frame& out)const{out={};out.id=le16(buffer_);out.length=payload_size();memcpy(out.bytes,buffer_+coc_header_bytes,out.length);}
    void consumed(){last_id_=le16(buffer_);memset(buffer_,0,total_);used_=total_=0;}
private:
    uint16_t limit_=0,used_=0,total_=0,last_id_=0;
    uint8_t buffer_[coc_header_bytes+max_frame_bytes]{};
};
class CocTx {
public:
    void begin(uint16_t id,const uint8_t* data,size_t n){
        put16(buffer_,id);put16(buffer_+2,uint16_t(n));memcpy(buffer_+4,data,n);
        total_=uint16_t(n+coc_header_bytes);sent_=0;
    }
    uint16_t payload_size()const{return uint16_t(total_-coc_header_bytes);}
    bool ready()const{return sent_<total_;}
    const uint8_t* next(size_t max,size_t& n)const{
        const size_t remaining=total_-sent_;n=remaining<max?remaining:max;return buffer_+sent_;
    }
    bool sent(size_t n){
        if(!n||n>size_t(total_-sent_))return false;
        sent_+=uint16_t(n);if(!ready())memset(buffer_,0,total_);return true;
    }
private:
    uint16_t total_=0,sent_=0;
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
// UI only. A successful take releases one RX slot; a successful queue
// copies the entire record and schedules the native host, not a new task.
bool smart_coc_can_send();
bool smart_coc_has_frame();
bool smart_coc_transfer_busy();
bool smart_coc_take(smart_link::Frame& out);
bool smart_coc_queue(uint16_t id,const uint8_t* data,size_t n);
#ifdef TWATCH_SIMULATOR
bool smart_coc_sim_connect(uint16_t handle,uint16_t peer_mtu=smart_link::coc_mtu);
bool smart_coc_sim_receive(uint16_t handle,const uint8_t* bytes,size_t n);
bool smart_coc_sim_take_tx(uint8_t* out,size_t capacity,size_t& n);
void smart_coc_sim_credit(bool available);
void smart_coc_sim_disconnect();
void smart_coc_sim_fail_register(bool fail);
void smart_coc_sim_fail_send(bool fail);
#endif
