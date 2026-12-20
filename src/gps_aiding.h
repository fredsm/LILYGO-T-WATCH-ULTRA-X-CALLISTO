#pragma once
#include <stdint.h>
#include <time.h>
#include <cmath>
#include <cstring>
// u-blox M10 MGA assistance frames and acknowledgment flow control.
namespace gps_aiding {
inline void put16(uint8_t* p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
inline void put32(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(8*i));}
inline void frame(uint8_t* p,unsigned n){
    p[0]=0xb5;p[1]=0x62;p[2]=0x13;p[3]=0x40;put16(p+4,uint16_t(n));
    uint8_t a=0,b=0;for(unsigned i=2;i<n+6;++i){a+=p[i];b+=a;}p[n+6]=a;p[n+7]=b;
}
inline bool time_frame(const tm& t,uint8_t (&p)[32],uint16_t uncertainty_s=30){
    if(t.tm_year<120||t.tm_year>199||t.tm_mon<0||t.tm_mon>11||t.tm_mday<1||t.tm_mday>31||t.tm_hour<0||t.tm_hour>23||t.tm_min<0||t.tm_min>59||t.tm_sec<0||t.tm_sec>59)return false;
    memset(p,0,sizeof(p));auto* q=p+6;q[0]=0x10;q[3]=0x80;put16(q+4,uint16_t(t.tm_year+1900));
    q[6]=uint8_t(t.tm_mon+1);q[7]=uint8_t(t.tm_mday);q[8]=uint8_t(t.tm_hour);q[9]=uint8_t(t.tm_min);q[10]=uint8_t(t.tm_sec);
    put16(q+16,uncertainty_s);frame(p,24);return true;
}
// Conservative, deliberately broad position uncertainty; no claim of a live fix.
// Unknown movement: 300 m/s travel allowance, skip rather than clamp.
// The useful bound is a policy limit, not a receiver guarantee.
constexpr uint32_t max_position_age=86400, max_position_error_cm=300000000;
inline uint32_t uncertainty_cm(uint32_t age_s,float accuracy_m=0){
    if(age_s>max_position_age||!std::isfinite(accuracy_m)||accuracy_m<0||
       accuracy_m>max_position_error_cm/100)return 0;
    double error=(accuracy_m>1000?accuracy_m:1000)*100.0+double(age_s)*30000;
    return error>max_position_error_cm?0:uint32_t(std::ceil(error));
}
inline bool position_frame(double lat,double lon,uint8_t (&p)[28],uint32_t error_cm){
    if(!error_cm||error_cm>max_position_error_cm||!std::isfinite(lat)||!std::isfinite(lon)||std::fabs(lat)>90||std::fabs(lon)>180)return false;
    memset(p,0,sizeof(p));auto* q=p+6;q[0]=1;
    put32(q+4,uint32_t(int32_t(std::lround(lat*1e7))));put32(q+8,uint32_t(int32_t(std::lround(lon*1e7))));
    put32(q+16,error_cm);frame(p,20);return true;
}
constexpr uint32_t max_time_age=30u*86400;
inline bool recent_sync(int32_t age,bool gps_or_ntp){return gps_or_ntp&&age>=0&&uint32_t(age)<=max_time_age;}
// 5 s initial allowance plus 100 ppm RTC drift, rounded upward.
constexpr uint16_t time_uncertainty(int32_t age_s){return uint16_t(5+(age_s>0?(uint32_t(age_s)+9999)/10000:0));}
inline bool recent_position(int64_t now,int64_t saved){return saved>=1577836800LL&&now>=saved&&now-saved<=max_position_age;}

// CFG-NAVSPG-ACKAIDING, RAM only. The data ACK (not this config write)
// establishes whether an assistance message was accepted by the receiver.
inline void enable_ack_frame(uint8_t (&p)[17]){
    const uint8_t command[]={0xb5,0x62,6,0x8a,9,0,0,1,0,0,0x25,0,0x11,0x10,1,0,0};
    memcpy(p,command,sizeof(p));
    uint8_t a=0,b=0;for(unsigned i=2;i<15;++i){a+=p[i];b+=a;}
    p[15]=a;p[16]=b;
}
struct Signature {
    uint8_t id=0, start[4]{};
    bool operator==(const Signature& other) const {
        return id==other.id && memcmp(start,other.start,sizeof(start))==0;
    }
};
// Bounded complete-frame validation; only assistance data, never commands
// in another UBX class. Further provider-specific allowlists are required.
inline bool signature(const uint8_t* p,unsigned size,Signature& out){
    if(!p||size<12||size>128||p[0]!=0xb5||p[1]!=0x62||p[2]!=0x13||
       unsigned(p[4])+(unsigned(p[5])<<8)!=size-8||p[3]==0x60)return false;
    uint8_t a=0,b=0;for(unsigned i=2;i<size-2;++i){a+=p[i];b+=a;}
    if(a!=p[size-2]||b!=p[size-1])return false;
    out.id=p[3];memcpy(out.start,p+6,4);return true;
}
enum class Result : uint8_t { None, Accepted, Rejected };
struct Ack { Signature message; Result result=Result::None; uint8_t reason=0; };
// Stream complete UBX frames, including unrelated frames, without storing
// their payload. Never mistake an embedded sync/ACK in a NAV-ORB payload
// for an actual acknowledgment. Stale/incomplete input expires on timeout.
class AckDecoder {
    uint8_t payload[8]{},cls=0,id=0,a=0,b=0;
    unsigned index=0,length=0;
    bool valid=false;
    uint32_t last=0;
public:
    void reset(){index=0;}
    bool feed(uint8_t c,uint32_t now,Ack& ack){
        if(index&&uint32_t(now-last)>750)reset();
        last=now;
        if(!index){if(c==0xb5)index=1;return false;}
        const unsigned i=index++;
        if(i==1){if(c!=0x62)index=c==0xb5?1:0;else a=b=0;return false;}
        if(i==2)cls=c;
        if(i==3)id=c;
        if(i==4)length=c;
        if(i==5){length|=unsigned(c)<<8;if(length>2048){reset();return false;}valid=true;}
        if(i==length+6&&i>=6){valid=c==a;return false;}
        if(i==length+7&&i>=7){
            reset();
            if(!valid||c!=b||cls!=0x13||id!=0x60||length!=8||payload[1]!=0||
               payload[0]>1||(payload[0]==1&&payload[2]!=0))return false;
            ack.result=payload[0]?Result::Accepted:Result::Rejected;
            ack.reason=payload[2];ack.message.id=payload[3];
            memcpy(ack.message.start,payload+4,4);return true;
        }
        a+=c;b+=a;
        if(i>=6&&i<14&&cls==0x13&&id==0x60&&length==8)payload[i-6]=c;
        return false;
    }
};
}
