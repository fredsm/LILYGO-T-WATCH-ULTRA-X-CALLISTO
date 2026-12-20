#pragma once
#include "gps_snapshot.h"
#include <cstdio>

// Maps presentation only. Do not use these gates for recording or navigation.
namespace gps_display {
enum class MarkerStyle:uint8_t { Hidden, SolidRed, HollowRed, HollowGrey };
constexpr uint32_t marker_grace_ms=7000;
constexpr uint64_t unknown_age=UINT64_MAX;
inline bool explicit_no_fix(const GpsSnapshot& f){return (f.receiver_fix_known&&!f.receiver_quality)||f.fix_type==1;}
inline bool marker_sample(const GpsSnapshot& f,uint32_t now){
    // External fixes retain their existing provider quality/expiry contract.
    return f.external?f.navigation_ready(now):f.satellites>=3&&f.fresh(now,marker_grace_ms+1);
}
inline bool motion_sample(const GpsSnapshot& f,uint32_t now){
    return f.external?f.navigation_ready(now):f.satellites>=3&&f.fresh(now,5000);
}
inline MarkerStyle marker_style(bool known,bool persisted,bool active,bool no_fix,uint64_t age){
    if(!known)return MarkerStyle::Hidden;
    if(active&&no_fix)return MarkerStyle::HollowGrey;
    return !persisted&&active&&age<=marker_grace_ms?MarkerStyle::SolidRed:MarkerStyle::HollowRed;
}
inline bool marker_age_label(MarkerStyle style,uint64_t age,char* out,size_t cap){
    if(!out||!cap)return false;
    out[0]=0;
    if((style!=MarkerStyle::HollowRed&&style!=MarkerStyle::HollowGrey)||age==unknown_age||age<=60000)return false;
    const uint64_t count=age<3600000?age/60000:age<86400000?age/3600000:age/86400000;
    const char* unit=age<3600000?(count==1?"min":"mins"):age<86400000?(count==1?"hr":"hrs"):(count==1?"day":"days");
    const int n=std::snprintf(out,cap,"(%llu %s ago)",(unsigned long long)count,unit);
    return n>0&&size_t(n)<cap;
}
}
