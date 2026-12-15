#pragma once
#include <stdint.h>
// The base firmware uses C++11. The simulator can also run the protocol
// vectors as compile-time checks.
#if __cplusplus >= 201402L
#define CALLISTO_ORBIT_CONSTEXPR constexpr
#else
#define CALLISTO_ORBIT_CONSTEXPR
#endif

// M10 SPG 5.10 sections 3.10.4/5, CFG-ANA-USE_ANA (0x10230001).
// Only the live RAM layer. Leave BBR, flash and the orbit error limit alone.
namespace gps_orbit {
enum class Reply : uint8_t { None, On, Off, Rejected };
enum class Send : uint8_t { Busy, Sent, Partial, Simulated };

inline CALLISTO_ORBIT_CONSTEXPR void request(bool on,uint8_t (&out)[33]){
    // VALSET v0 (RAM mask 1) followed by VALGET v0 (RAM layer 0).
    const uint8_t frames[]={
        0xb5,0x62,0x06,0x8a,9,0, 0,1,0,0, 1,0,0x23,0x10,0, 0,0,
        0xb5,0x62,0x06,0x8b,8,0, 0,0,0,0, 1,0,0x23,0x10, 0xcd,0xeb
    };
    static_assert(sizeof(frames)==sizeof(out),"UBX orbit request length");
    for(unsigned i=0;i<sizeof(out);++i)out[i]=frames[i];
    out[14]=on?1:0;
    uint8_t a=0,b=0;
    for(unsigned i=2;i<15;++i){a+=out[i];b+=a;}
    out[15]=a;out[16]=b;
}

// Only accept a single-key RAM readback, never infer the value from a
// generic ACK. Track a partial response across bounded UART reads.
class Decoder {
    uint8_t buf[17]{};
    unsigned used=0;
public:
    CALLISTO_ORBIT_CONSTEXPR void reset(){used=0;}
    CALLISTO_ORBIT_CONSTEXPR Reply feed(uint8_t byte){
        // None of the accepted frames contains another sync byte.
        if(byte==0xb5)used=0;
        if(!used && byte!=0xb5)return Reply::None;
        buf[used++]=byte;
        if(used<6)return Reply::None;
        const bool nak=buf[2]==5 && buf[3]==0 && buf[4]==2;
        const bool value=buf[2]==6 && buf[3]==0x8b && buf[4]==9;
        if(buf[1]!=0x62 || buf[5]!=0 || (!nak&&!value)){reset();return Reply::None;}
        const unsigned end=6+buf[4];
        if(used<end+2)return Reply::None;
        reset();
        uint8_t a=0,b=0;
        for(unsigned i=2;i<end;++i){a+=buf[i];b+=a;}
        if(buf[end]!=a||buf[end+1]!=b)return Reply::None;
        if(nak)return buf[6]==6 && (buf[7]==0x8a||buf[7]==0x8b)?Reply::Rejected:Reply::None;
        const uint8_t expected[]={1,0,0,0,1,0,0x23,0x10};
        for(unsigned i=0;i<sizeof(expected);++i)if(buf[6+i]!=expected[i])return Reply::None;
        if(buf[14]>1)return Reply::None;
        return buf[14]?Reply::On:Reply::Off;
    }
};
}
#undef CALLISTO_ORBIT_CONSTEXPR
