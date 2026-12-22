#pragma once
#include "phone_gateway_protocol.h"
#include <cstring>

// Single bounded, generation-scoped HTTPS byte stream. No IP packets or
// inbound sockets. IDs are independent of the gateway-control service.
namespace phone_relay {
constexpr uint8_t service=2, min_frame=64;
enum class Op:uint8_t { Open=1, Write, Read, Close };
constexpr uint8_t eof=5;
inline bool public_host(const char* host){
    if(!host)return false;
    size_t n=0,label=0;bool dot=false,alpha=false;
    for(;host[n]&&n<96;++n){
        char c=host[n];
        if(c=='.'){
            if(!label||host[n-1]=='-')return false;
            dot=true;label=0;alpha=false;continue;
        }
        bool a=c>='a'&&c<='z';
        if(!a&&!(c>='0'&&c<='9')&&c!='-')return false;
        if((!label&&c=='-')||++label>63)return false;
        alpha|=a;
    }
    if(!dot||label<2||!alpha||n>=96)return false;
    for(size_t i=n-label;i<n;++i)if(host[i]<'a'||host[i]>'z')return false;
    return n>0&&host[n-1]!='-'&&
        std::strcmp(host+n-label,"local")&&std::strcmp(host+n-label,"localhost")&&
        std::strcmp(host+n-label,"internal")&&std::strcmp(host+n-label,"onion");
}
enum class State:uint8_t { Idle,Queued,Sent,Done,Abort };
struct Exchange {
    uint32_t generation=0,token=0,serial=0,started=0;
    uint16_t id=1,limit=0,length=0,read_max=0;
    bool opened=false;
    Op op=Op::Open;State state=State::Idle;
    uint8_t body[smart_link::max_frame_bytes-phone_gateway::header_bytes]{};
    void reset(uint32_t gen,uint16_t frame){
        if(generation!=gen){id=1;generation=gen;}
        token=0;limit=frame;opened=false;state=State::Idle;
    }
    uint32_t reserve(uint32_t gen,uint16_t frame){
        if(token||!gen||frame<min_frame||frame>smart_link::max_frame_bytes)return 0;
        reset(gen,frame);if(++serial==0)++serial;return token=serial;
    }
    bool submit(uint32_t t,Op cmd,const uint8_t* data,size_t n,uint32_t now){
        if(!t||t!=token||state!=State::Idle||id==UINT16_MAX||n>limit-phone_gateway::header_bytes||(!data&&n))return false;
        if(cmd==Op::Open){
            if(opened||!n||n>=96)return false;
            char host[96]{};std::memcpy(host,data,n);
            if(std::strlen(host)!=n||!public_host(host))return false;
        }else if(!opened)return false;
        if(cmd==Op::Write&&!n)return false;
        if(cmd==Op::Read){
            if(n!=2)return false;
            read_max=smart_link::le16(data);
            if(!read_max||read_max>limit-phone_gateway::header_bytes-1)return false;
        }
        if(cmd==Op::Close&&n)return false;
        ++id;op=cmd;length=uint16_t(n);started=now;
        if(n)std::memcpy(body,data,n);
        state=State::Queued;return true;
    }
    size_t request(uint8_t* out,size_t cap)const{
        return state==State::Queued?phone_gateway::encode(out,cap,phone_gateway::Kind::Request,service,uint8_t(op),id,body,length):0;
    }
    void sent(uint16_t request_id){if(state==State::Queued&&id==request_id)state=State::Sent;}
    void tick(uint32_t now){
        if((state==State::Queued||state==State::Sent)&&uint32_t(now-started)>=phone_gateway::request_timeout_ms)state=State::Abort;
    }
    void receive(const uint8_t* data,size_t n){
        phone_gateway::Header h{};
        if(!phone_gateway::decode(data,n,h)||h.service!=service||h.kind!=phone_gateway::Kind::Reply){if(token)state=State::Abort;return;}
        if(h.id<id||(h.id==id&&state!=State::Sent))return;
        if(!token)return;
        if(h.id!=id||h.operation!=uint8_t(op)||!h.length||n>limit){state=State::Abort;return;}
        auto* b=data+phone_gateway::header_bytes;
        if(b[0]>eof||(b[0]==eof&&op!=Op::Read)||
           ((b[0]!=0||op!=Op::Read)&&h.length!=1)||
           (op==Op::Read&&h.length>size_t(read_max)+1)){state=State::Abort;return;}
        if(b[0]==0&&op==Op::Open)opened=true;
        if(b[0]==0&&op==Op::Close)opened=false;
        length=h.length;std::memcpy(body,b,length);state=State::Done;
    }
    // Returns 0 while waiting, -1 on cancellation, or exact reply size.
    int take(uint32_t t,uint8_t* out,size_t cap){
        if(!t||t!=token||state==State::Abort)return -1;
        if(state!=State::Done)return 0;
        if(cap<length||!out){state=State::Abort;return -1;}
        std::memcpy(out,body,length);state=State::Idle;return length;
    }
    void release(uint32_t t){
        if(!t||t!=token)return;
        if(opened||state==State::Queued||state==State::Sent||state==State::Abort){state=State::Abort;return;}
        token=0;state=State::Idle;
    }
};
}
// UI reserves; worker submits/takes/releases; no BLE driver calls from worker.
uint32_t phone_relay_reserve(uint32_t generation,uint16_t frame);
uint16_t phone_relay_limit(uint32_t token);
bool phone_relay_submit(uint32_t token,phone_relay::Op op,const uint8_t* data,size_t size);
int phone_relay_take(uint32_t token,uint8_t* out,size_t cap);
void phone_relay_release(uint32_t token);
void phone_relay_tick(uint32_t generation,bool permitted,uint32_t now);
void phone_relay_block();
bool phone_relay_busy();
void phone_relay_receive(const uint8_t* data,size_t size);
