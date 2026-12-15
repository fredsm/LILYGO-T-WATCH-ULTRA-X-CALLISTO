#pragma once
#include <stdint.h>
#include <time.h>
#include <cmath>
#include <cstring>
// u-blox M10 MGA-INI frames, little endian; no configuration or reset commands.
namespace gps_aiding {
inline void put16(uint8_t* p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
inline void put32(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(8*i));}
inline void frame(uint8_t* p,unsigned n){
    p[0]=0xb5;p[1]=0x62;p[2]=0x13;p[3]=0x40;put16(p+4,uint16_t(n));
    uint8_t a=0,b=0;for(unsigned i=2;i<n+6;++i){a+=p[i];b+=a;}p[n+6]=a;p[n+7]=b;
}
inline bool time_frame(const tm& t,uint8_t (&p)[32]){
    if(t.tm_year<120||t.tm_year>199||t.tm_mon<0||t.tm_mon>11||t.tm_mday<1||t.tm_mday>31||t.tm_hour<0||t.tm_hour>23||t.tm_min<0||t.tm_min>59||t.tm_sec<0||t.tm_sec>59)return false;
    memset(p,0,sizeof(p));auto* q=p+6;q[0]=0x10;q[3]=0x80;put16(q+4,uint16_t(t.tm_year+1900));
    q[6]=uint8_t(t.tm_mon+1);q[7]=uint8_t(t.tm_mday);q[8]=uint8_t(t.tm_hour);q[9]=uint8_t(t.tm_min);q[10]=uint8_t(t.tm_sec);
    put16(q+16,30);frame(p,24);return true;
}
// Conservative, deliberately broad position uncertainty; no claim of a live fix.
// Allow 1 km initial error plus 100 m/s travel. Keep the broad default for unknown ages.
constexpr uint32_t uncertainty_cm(uint32_t age_s){
    return age_s>=990?10000000u:100000u+age_s*10000u;
}
inline bool position_frame(double lat,double lon,uint8_t (&p)[28],uint32_t age_s=UINT32_MAX){
    if(!std::isfinite(lat)||!std::isfinite(lon)||std::fabs(lat)>90||std::fabs(lon)>180)return false;
    memset(p,0,sizeof(p));auto* q=p+6;q[0]=1;
    put32(q+4,uint32_t(int32_t(std::lround(lat*1e7))));put32(q+8,uint32_t(int32_t(std::lround(lon*1e7))));
    put32(q+16,uncertainty_cm(age_s));frame(p,20);return true;
}
inline bool recent_sync(int32_t age,bool gps_or_ntp){return gps_or_ntp&&age>=0&&age<=21600;}
inline bool recent_position(int64_t now,int64_t saved){return saved>=1577836800LL&&now>=saved&&now-saved<=900;}
}
