#pragma once
#include "gps_aiding.h"
#include <cstddef>
namespace gps_aga {
inline constexpr char assistnow_url[]="https://assistnow.services.u-blox.com/GetAssistNowData.ashx";
inline constexpr char assistnow_origin[]="https://assistnow.services.u-blox.com";
inline constexpr char assistnow_user[]="gps-aga-chipcode";
inline constexpr char assistnow_reference[]="gps-aga-ublox";
// Three days for GPS, Galileo, BeiDou and GLONASS, with a small bounded margin.
constexpr unsigned frame_size=84, max_bytes=42*1024;
// MIA-M10Q's published predictive/offline support excludes BeiDou; the
// receiver can still acquire BeiDou from satellites and calculate native orbits.
inline bool m10q_predictive_supported(unsigned gnss){return gnss==0||gnss==2||gnss==6;}
// Preserve a current-day cache first, otherwise any validated copy. The
// staging file can be the sole surviving copy after interrupted publication.
inline bool recover_stage(bool primary_good,bool primary_today,bool old_good,bool old_today,bool part_good,bool part_today){
    return (part_today&&!primary_today&&!old_today)||(part_good&&!primary_good&&!old_good);
}
inline bool rotate_primary(bool primary_good,bool primary_today,bool old_today){
    return primary_today||(primary_good&&!old_today);
}
inline bool date_ok(unsigned y,unsigned m,unsigned d){
    if(y<20||y>99||m<1||m>12||d<1)return false;
    const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return d<=days[m-1]+(m==2&&y%4==0);
}
inline bool ano_frame(const uint8_t* p,unsigned n){
    gps_aiding::Signature s;
    if(n!=frame_size||!gps_aiding::signature(p,n,s)||s.id!=0x20||p[6]!=0||p[7]!=0||p[8]==0||p[9]>6||!date_ok(p[10],p[11],p[12]))return false;
    // Accept the provider format for four constellations, with bounded SV IDs.
    // Receiver-specific eligibility is checked separately before injection.
    return (p[9]==0&&p[8]<=32)||(p[9]==2&&p[8]<=36)||(p[9]==3&&p[8]<=63)||(p[9]==6&&p[8]<=32);
}
inline bool same_day(const uint8_t* p,const tm& utc){
    return int(p[10])+100==utc.tm_year&&int(p[11])==utc.tm_mon+1&&int(p[12])==utc.tm_mday;
}
inline bool validate(const uint8_t* p,size_t n,const tm* day=nullptr){
    if(!p||!n||n>max_bytes||n%frame_size)return false;
    bool match=!day;
    for(size_t i=0;i<n;i+=frame_size){if(!ano_frame(p+i,frame_size))return false;if(day&&m10q_predictive_supported(p[i+9])&&same_day(p+i,*day))match=true;}
    return match;
}
inline uint32_t day_key(const tm& day){
    if(day.tm_year<120||day.tm_year>199||day.tm_mon<0||day.tm_mon>11||day.tm_mday<1||
       !date_ok(unsigned(day.tm_year-100),unsigned(day.tm_mon+1),unsigned(day.tm_mday)))return 0;
    return unsigned(day.tm_year-100)*10000u+unsigned(day.tm_mon+1)*100u+unsigned(day.tm_mday);
}
inline tm following_day(tm day){
    if(!day_key(day))return tm{};
    if(date_ok(unsigned(day.tm_year-100),unsigned(day.tm_mon+1),unsigned(day.tm_mday+1)))++day.tm_mday;
    else{day.tm_mday=1;if(++day.tm_mon==12){day.tm_mon=0;++day.tm_year;}}
    return day;
}
// Persist before admitting a direct request. A failed/ambiguous attempt still
// consumes one reservation; clock rollback never reopens an earlier quota.
inline bool reserve_daily(uint32_t prior,const tm& day,uint32_t& next){
    const uint32_t key=day_key(day),old=prior>>2,count=prior&3;
    if(!key||old>key||(prior&&(!old||!count||count>2))||(old==key&&count>=2))return false;
    next=(key<<2)|(old==key?count+1:1);return true;
}
inline bool chipcode_valid(const char* s){
    if(!s||strlen(s)!=28)return false;
    for(unsigned i=0;i<28;++i){const char c=s[i];
        if(c=='='){if(i<26)return false;for(;i<28;++i)if(s[i]!='=')return false;return true;}
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/'||c=='-'||c=='_'))return false;
    }
    return true;
}
inline uint32_t checksum(const void* data,size_t n,uint32_t h=2166136261u){
    auto p=static_cast<const uint8_t*>(data);while(n--){h^=*p++;h*=16777619u;}return h;
}
// DBD is receiver-private data, NOT a provider assistance frame. gps_dbd
// verifies the complete count, physical receiver identity and firmware
// before encrypted persistence.
inline bool dbd_frame(const uint8_t* p,size_t n){
    if(!p||n<20||n>172||p[0]!=0xb5||p[1]!=0x62||p[2]!=0x13||p[3]!=0x80||
       size_t(p[4])+size_t(p[5])*256!=n-8)return false;
    uint8_t a=0,b=0;for(size_t i=2;i<n-2;++i){a+=p[i];b+=a;}
    return a==p[n-2]&&b==p[n-1];
}
}
