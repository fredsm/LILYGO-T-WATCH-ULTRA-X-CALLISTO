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
    SecurePairing=1u<<0, GattFallback=1u<<1, L2capCoc=1u<<2, DuplexRecords=1u<<3, ServiceSessions=1u<<4, GatewayServices=1u<<5
};
constexpr uint16_t known_features=SecurePairing|GattFallback|L2capCoc|DuplexRecords|ServiceSessions|GatewayServices;
// Fixed baseline ATT values: no MTU negotiation required for fallback.
constexpr size_t value_bytes=20,fragment_header_bytes=6,fragment_payload_bytes=value_bytes-fragment_header_bytes;
constexpr uint16_t max_frame_bytes=256;
// LE dynamic PSM, discovered over authenticated GATT, never an identity.
// MTU fits one credit with the pinned NimBLE 248-byte MPS (including SDU length).
constexpr uint16_t coc_psm=0x0081,coc_mtu=240,coc_min_peer_mtu=64;
constexpr size_t coc_header_bytes=4;
constexpr uint32_t coc_open_ms=10000;
constexpr uint32_t step_timeout_ms=5000;
// Persistent-session liveness handshake: exactly [version, kind, ID LE16].
// Request ID 1 is reserved for the watch's initial probe. No remote services
// are dispatched here; subsequent service records belong to Stage 5.
constexpr uint8_t session_probe[]={1,1,1,0};
constexpr uint8_t session_reply[]={1,2,1,0};
struct Frame {uint16_t id=0,length=0;uint8_t bytes[max_frame_bytes]{};};
enum class Channel:uint8_t { Control, Data };
enum class Transport:uint8_t { None=0, Gatt=1, Coc=2 };
struct Capabilities {
    uint8_t protocol_major=major,protocol_minor=minor;
    uint16_t features=SecurePairing,max_frame=0,psm=0;
};
inline Capabilities local_capabilities(bool coc=false,bool duplex=false,bool services=false,bool gateway=false){return {major,minor,uint16_t(SecurePairing|GattFallback|(coc?L2capCoc:0)|(duplex?DuplexRecords:0)|(services?ServiceSessions:0)|(gateway&&services&&duplex?GatewayServices:0)),max_frame_bytes,uint16_t(coc?coc_psm:0)};}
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
       ((flags&L2capCoc)!=0)!=(psm!=0)||
       ((flags&GatewayServices)&&((flags&(DuplexRecords|ServiceSessions))!=(DuplexRecords|ServiceSessions))))return false;
    out={p[0],p[1],flags,frame,psm};return true;
}
// Control envelope. Stage 2 accepts only Hello and SelectTransport requests.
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
inline size_t encode_control(uint8_t (&out)[value_bytes],Opcode op,uint16_t id,const uint8_t* payload,size_t n){
    if(!id||n>value_bytes-control_header_bytes||(!payload&&n))return 0;
    out[0]=major;out[1]=uint8_t(op);put16(out+2,id);put16(out+4,uint16_t(n));
    for(size_t i=0;i<n;++i)out[control_header_bytes+i]=payload[i];
    return control_header_bytes+n;
}
// One ordered logical frame per direction. No zero-length, sparse or
// overlapping chunks; canonical fragment size prevents tiny-write floods.
struct Fragment {uint16_t id,offset,total;size_t size;};
inline bool decode_fragment(const uint8_t* p,size_t n,Fragment& out){
    if(!p||n<=fragment_header_bytes||n>value_bytes)return false;
    const uint16_t id=le16(p),offset=le16(p+2),total=le16(p+4);
    if(!id||!total||total>max_frame_bytes||offset>=total||offset%fragment_payload_bytes)return false;
    const size_t remaining=total-offset,expected=remaining<fragment_payload_bytes?remaining:fragment_payload_bytes;
    if(n!=fragment_header_bytes+expected)return false;
    out={id,offset,total,expected};return true;
}
inline size_t encode_fragment(uint8_t (&out)[value_bytes],uint16_t id,uint16_t offset,uint16_t total,const uint8_t* frame){
    if(!frame||!id||!total||total>max_frame_bytes||offset>=total||offset%fragment_payload_bytes)return 0;
    const size_t remaining=total-offset,n=remaining<fragment_payload_bytes?remaining:fragment_payload_bytes;
    put16(out,id);put16(out+2,offset);put16(out+4,total);
    for(size_t i=0;i<n;++i)out[fragment_header_bytes+i]=frame[offset+i];
    return fragment_header_bytes+n;
}
}
