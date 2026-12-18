#pragma once
#include "gps_aiding.h"
#include <cstddef>
namespace gps_aga {
constexpr unsigned frame_size=84, max_bytes=32760;
inline bool date_ok(unsigned y,unsigned m,unsigned d){
    if(y<20||y>99||m<1||m>12||d<1)return false;
    const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return d<=days[m-1]+(m==2&&y%4==0);
}
inline bool ano_frame(const uint8_t* p,unsigned n){
    gps_aiding::Signature s;
    if(n!=frame_size||!gps_aiding::signature(p,n,s)||s.id!=0x20||p[6]!=0||p[7]!=0||p[8]==0||p[9]>6||!date_ok(p[10],p[11],p[12]))return false;
    // GPS, Galileo and GLONASS only, with bounded satellite identifiers.
    return (p[9]==0&&p[8]<=32)||(p[9]==2&&p[8]<=36)||(p[9]==6&&p[8]<=32);
}
inline bool same_day(const uint8_t* p,const tm& utc){
    return int(p[10])+100==utc.tm_year&&int(p[11])==utc.tm_mon+1&&int(p[12])==utc.tm_mday;
}
inline bool validate(const uint8_t* p,size_t n,const tm* day=nullptr){
    if(!p||!n||n>max_bytes||n%frame_size)return false;
    bool match=!day;
    for(size_t i=0;i<n;i+=frame_size){if(!ano_frame(p+i,frame_size))return false;if(day&&same_day(p+i,*day))match=true;}
    return match;
}
inline uint32_t checksum(const void* data,size_t n,uint32_t h=2166136261u){
    auto p=static_cast<const uint8_t*>(data);while(n--){h^=*p++;h*=16777619u;}return h;
}
// AGA-H groundwork only. DBD is receiver-private data, NOT a provider
// assistance frame. A future backup reader must verify the complete count,
// physical receiver identity and firmware before encrypted persistence.
inline bool dbd_frame(const uint8_t* p,size_t n){
    if(!p||n<20||n>172||p[0]!=0xb5||p[1]!=0x62||p[2]!=0x13||p[3]!=0x80||
       size_t(p[4])+size_t(p[5])*256!=n-8)return false;
    uint8_t a=0,b=0;for(size_t i=2;i<n-2;++i){a+=p[i];b+=a;}
    return a==p[n-2]&&b==p[n-1];
}
}
