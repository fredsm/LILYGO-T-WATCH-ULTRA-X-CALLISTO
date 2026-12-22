#pragma once
#include "ble_smart_link_protocol.h"

// Stage 5: additive application records after the authenticated Stage 4
// probe. These records are the same over GATT and CoC, not IP packets.
// No service is authorized by the capability bit alone.
namespace phone_gateway {
constexpr uint8_t version=1;
constexpr uint8_t control_service=1, snapshot_operation=1;
constexpr size_t header_bytes=8,snapshot_bytes=4,min_frame_bytes=header_bytes+snapshot_bytes;
constexpr uint32_t request_timeout_ms=10000,status_fresh_ms=120000;
enum class Kind:uint8_t { Request=0x10, Reply=0x11, Update=0x12 };
enum class Result:uint8_t { Ok, Denied, Unavailable, Unsupported, Error };
enum Service:uint16_t { TcpRelay=1u<<0, Location=1u<<1, Compute=1u<<2 };
constexpr uint16_t known_services=TcpRelay|Location|Compute;
enum NetworkFlag:uint8_t { Present=1u<<0, Internet=1u<<1, Validated=1u<<2,
    Cellular=1u<<3, Wifi=1u<<4, Metered=1u<<5 };
constexpr uint8_t known_network_flags=Present|Internet|Validated|Cellular|Wifi|Metered;

struct Header {Kind kind;uint8_t service,operation;uint16_t id,length;};
struct Snapshot {uint16_t services=0;uint8_t network=0;};
inline bool decode(const uint8_t* p,size_t n,Header& h){
    if(!p||n<header_bytes||n>smart_link::max_frame_bytes||p[0]!=version||
       p[1]<uint8_t(Kind::Request)||p[1]>uint8_t(Kind::Update)||!p[2]||!p[3])return false;
    const auto id=smart_link::le16(p+4),len=smart_link::le16(p+6);
    if(n!=header_bytes+len||((p[1]==uint8_t(Kind::Update))!=(id==0)))return false;
    h={Kind(p[1]),p[2],p[3],id,len};return true;
}
inline size_t encode(uint8_t* out,size_t cap,Kind kind,uint8_t service,uint8_t op,
                     uint16_t id,const uint8_t* body,size_t n){
    if(!out||!service||!op||kind<Kind::Request||kind>Kind::Update||
       ((kind==Kind::Update)!=(id==0))||n>smart_link::max_frame_bytes-header_bytes||
       cap<header_bytes+n||(!body&&n))return 0;
    out[0]=version;out[1]=uint8_t(kind);out[2]=service;out[3]=op;
    smart_link::put16(out+4,id);smart_link::put16(out+6,uint16_t(n));
    for(size_t i=0;i<n;++i)out[header_bytes+i]=body[i];
    return header_bytes+n;
}
inline bool valid_network(uint8_t f){
    return !(f&~known_network_flags)&&(!(f&~Present)||(f&Present))&&
        (!(f&Validated)||(f&Internet));
}
inline bool decode_snapshot(const uint8_t* p,size_t n,Snapshot& out){
    if(!p||n!=snapshot_bytes||p[0]!=uint8_t(Result::Ok)||
       (smart_link::le16(p+1)&~known_services)||!valid_network(p[3]))return false;
    out={smart_link::le16(p+1),p[3]};return true;
}

// One request, no heap, no automatic retry after an ambiguous send.
// IDs start at 2 (1 reserved for the Stage 4 application probe), and
// are monotonic within the ACL/session generation. Updates cannot create
// or broaden the peer capability set established by an explicit reply.
enum class State:uint8_t { Offline, Unsupported, Queued, Awaiting, Ready, TimedOut, Denied, Failed, ProtocolError };
class SnapshotExchange {
public:
    void begin(uint32_t generation,bool supported,uint32_t now){
        *this={};generation_=generation;supported_=generation&&supported;
        state_=!generation?State::Offline:!supported?State::Unsupported:State::Queued;
        if(state_==State::Queued){id_=2;started_=now;}
    }
    bool refresh(uint32_t now){
        if(!generation_||state_==State::Offline||state_==State::Unsupported||
           state_==State::Queued||state_==State::Awaiting||id_==UINT16_MAX)return false;
        ++id_;state_=State::Queued;started_=now;current_={};return true;
    }
    void tick(uint32_t now){
        if((state_==State::Queued||state_==State::Awaiting)&&uint32_t(now-started_)>=request_timeout_ms){
            state_=State::TimedOut;current_={};
        }
    }
    size_t request(uint8_t* out,size_t cap)const{
        return state_==State::Queued?encode(out,cap,Kind::Request,control_service,snapshot_operation,id_,nullptr,0):0;
    }
    void sent(){if(state_==State::Queued)state_=State::Awaiting;}
    void receive(const uint8_t* data,size_t n,uint32_t now){
        if(!supported_)return;
        tick(now);
        Header h{};
        if(!decode(data,n,h)||h.service!=control_service||h.operation!=snapshot_operation||h.kind==Kind::Request){
            fail();return;
        }
        const auto* body=data+header_bytes;
        if(h.kind==Kind::Reply){
            // Late/duplicate replies never authorize or refresh a snapshot.
            if(h.id<id_||(h.id==id_&&state_!=State::Awaiting))return;
            if(h.id!=id_){fail();return;}
            if(h.length==1&&body[0]>=uint8_t(Result::Denied)&&body[0]<=uint8_t(Result::Error)){
                current_={};state_=body[0]==uint8_t(Result::Denied)?State::Denied:
                    body[0]==uint8_t(Result::Unsupported)?State::Unsupported:State::Failed;return;
            }
            Snapshot next{};
            if(!decode_snapshot(body,h.length,next)){fail();return;}
            current_=next;offered_=next.services;state_=State::Ready;observed_=now;return;
        }
        // Events are accepted only after a correlated reply in this session.
        // A decrease in offered services is immediate; an increase requires
        // an explicit new snapshot (e.g. a newly approved Android service).
        if(state_!=State::Ready)return;
        Snapshot next{};
        if(!decode_snapshot(body,h.length,next)||(next.services&~offered_)){fail();return;}
        current_=next;offered_=next.services;observed_=now;
    }
    bool supported()const{return supported_;}
    State state()const{return state_;}
    uint32_t generation()const{return generation_;}
    bool fresh(uint32_t now)const{return state_==State::Ready&&uint32_t(now-observed_)<status_fresh_ms;}
    Snapshot snapshot()const{return current_;}
private:
    void fail(){state_=State::ProtocolError;current_={};}
    State state_=State::Offline;
    bool supported_=false;
    Snapshot current_{};
    uint16_t id_=0,offered_=0;
    uint32_t generation_=0,started_=0,observed_=0;
};
}
