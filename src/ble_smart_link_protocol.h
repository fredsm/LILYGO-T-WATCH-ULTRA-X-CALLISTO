#pragma once
#include <stdint.h>
#include <stddef.h>

// CALLISTO Smart Link wire contract v1. No native struct layout on the wire.
namespace smart_link {
constexpr uint8_t major=1,minor=0;
// Canonical UUIDs: b2c576a6-53a9-42e1-8c57-42d3faa7e4XX.
// NimBLE and legacy advertising use the little-endian UUID byte order.
constexpr uint8_t service_id=0x3c,capabilities_id=0x3d,control_id=0x3e,
                  rx_id=0x3f,tx_id=0x40;
constexpr uint8_t uuid_tail[]={0xe4,0xa7,0xfa,0xd3,0x42,0x57,0x8c,0xe1,
                               0x42,0xa9,0x53,0xa6,0x76,0xc5,0xb2};
constexpr size_t capability_bytes=12;
enum Feature:uint16_t {
    SecurePairing=1u<<0, GattFallback=1u<<1, L2capCoc=1u<<2
};
constexpr uint16_t known_features=SecurePairing|GattFallback|L2capCoc;
struct Capabilities {
    uint8_t protocol_major=major,protocol_minor=minor;
    uint16_t features=SecurePairing,max_frame=0,psm=0;
};
inline uint16_t le16(const uint8_t* p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline void put16(uint8_t* p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
inline void encode_capabilities(uint8_t (&out)[capability_bytes],const Capabilities& c={}){
    out[0]=c.protocol_major;out[1]=c.protocol_minor;out[2]=capability_bytes;out[3]=0;
    put16(out+4,c.features);put16(out+6,c.max_frame);put16(out+8,c.psm);put16(out+10,0);
}
inline bool decode_capabilities(const uint8_t* p,size_t n,Capabilities& out){
    if(!p||n!=capability_bytes||p[0]!=major||p[2]!=capability_bytes||p[3]||le16(p+10))return false;
    const uint16_t flags=le16(p+4),frame=le16(p+6),psm=le16(p+8);
    if(!(flags&SecurePairing)||((flags&(GattFallback|L2capCoc))!=0)!=(frame!=0)||
       ((flags&L2capCoc)!=0)!=(psm!=0))return false;
    out={p[0],p[1],flags,frame,psm};return true;
}
// Reserved control envelope for 2D; no command accepted by 2A-2C.
// [major, opcode, request ID LE16, payload length LE16, payload].
constexpr size_t control_header_bytes=6,max_control_payload=64;
enum class Opcode:uint8_t { Hello=1, HelloReply=2, SelectTransport=3, Status=4 };
struct ControlHeader {Opcode opcode;uint16_t request_id,payload_size;};
inline bool decode_control(const uint8_t* p,size_t n,ControlHeader& out){
    if(!p||n<control_header_bytes||p[0]!=major||p[1]<1||p[1]>4)return false;
    const auto id=le16(p+2),len=le16(p+4);
    if(!id||len>max_control_payload||n!=control_header_bytes+len)return false;
    out={Opcode(p[1]),id,len};return true;
}
}
