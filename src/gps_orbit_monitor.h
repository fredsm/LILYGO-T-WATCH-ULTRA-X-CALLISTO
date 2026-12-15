#pragma once
#include <stdint.h>
#if __cplusplus >= 201402L
#define GPS_MONITOR_CONSTEXPR constexpr
#else
#define GPS_MONITOR_CONSTEXPR
#endif
namespace gps_orbit {
// Only satellite identities, never coordinates or receiver database contents.
struct Coverage {
    uint64_t sv[4]{};
    GPS_MONITOR_CONSTEXPR unsigned count(const Coverage* prior=nullptr) const {
        unsigned n=0;
        for(unsigned i=0;i<4;++i){
            uint64_t bits=prior?(sv[i]&prior->sv[i]):sv[i];
            while(bits){bits&=bits-1;++n;}
        }
        return n;
    }
};
struct Observation {
    Coverage coverage;
    uint32_t status_at=0,coverage_at=0;
    bool status_valid=false,coverage_valid=false,enabled=false,busy=false;
    uint8_t idle_samples=0;
    GPS_MONITOR_CONSTEXPR bool fresh(uint32_t now) const {return status_valid && uint32_t(now-status_at)<6500;}
};
struct Grace {
    bool active=false;
    uint32_t started=0;
    GPS_MONITOR_CONSTEXPR bool wait(const Observation& s,uint32_t now){
        if(!active && s.fresh(now) && s.enabled && s.busy){active=true;started=now;}
        if(active && (uint32_t(now-started)>=15000 ||
            (s.fresh(now) && (!s.enabled || (!s.busy && s.idle_samples>=2)))))active=false;
        return active;
    }
};
// UBX-NAV-AOPSTATUS and UBX-NAV-ORB polls. Both have empty payloads.
inline GPS_MONITOR_CONSTEXPR void poll(bool database,uint8_t (&out)[8]){
    out[0]=0xb5;out[1]=0x62;out[2]=1;out[3]=database?0x34:0x60;
    out[4]=out[5]=0;out[6]=1+out[3];out[7]=uint8_t(4+3*out[3]);
}
// Streaming decoder. NAV-ORB may span several UART chunks. Accumulate only
// usable autonomous orbits, committing them after both checksums match.
class Monitor {
    Coverage pending;
    uint32_t last=0;
    unsigned index=0,length=0;
    uint8_t id=0,a=0,b=0,gnss=0,sv=0,flags=0,status=0;
    bool valid=false;
public:
    Observation sample;
    GPS_MONITOR_CONSTEXPR void reset(){index=0;sample=Observation{};}
    GPS_MONITOR_CONSTEXPR bool feed(uint8_t c,uint32_t now,bool& published){
        published=false;
        if(index && uint32_t(now-last)>750)index=0;
        if(!index && c!=0xb5)return false;
        last=now;
        const unsigned i=index++;
        if(i==0){a=b=0;return true;}
        if((i==1 && c!=0x62)||(i==2 && c!=1)||(i==3 && c!=0x34 && c!=0x60)){
            index=0;return false;
        }
        if(i==1)return true;
        if(i==3)id=c;
        if(i==4)length=c;
        if(i==5){
            length+=unsigned(c)<<8;
            if(id==0x60?length!=16:(length<8||length>1538||(length-8)%6)){
                index=0;return true;
            }
            valid=true;
            if(id==0x34)pending=Coverage{};
        }
        if(i>=6 && i==length+6){valid=valid&&c==a;return true;}
        if(i>=6 && i==length+7){
            index=0;
            if(!valid||c!=b)return true;
            if(id==0x34){
                sample.coverage=pending;sample.coverage_at=now;sample.coverage_valid=true;
            }else{
                if(status || !sample.fresh(now) || !sample.enabled)sample.idle_samples=0;
                if(!status && sample.idle_samples<2)++sample.idle_samples;
                sample.status_at=now;sample.status_valid=true;sample.enabled=flags&1;sample.busy=status!=0;
            }
            published=true;return true;
        }
        a+=c;b+=a;
        if(i<6)return true;
        const unsigned offset=i-6;
        if(id==0x60){
            if(offset==4)flags=c;
            if(offset==5)status=c;
        }else if(offset==4)valid=c==1;
        else if(offset==5)valid=valid && length==8+6u*c;
        else if(offset>=8){
            switch((offset-8)%6){
                case 0:gnss=c;break;
                case 1:sv=c;break;
                case 5:{
                    // GPS, Galileo, BeiDou, GLONASS. Usability 0 is expired, 31 unknown.
                    unsigned slot=gnss==0?0:gnss==2?1:gnss==3?2:gnss==6?3:4;
                    if(slot<4 && sv>=1 && sv<=64 && (c>>5)==2 && (c&31)>0 && (c&31)<31)
                        pending.sv[slot]|=uint64_t(1)<<(sv-1);
                    break;
                }
            }
        }
        return true;
    }
};
}
#undef GPS_MONITOR_CONSTEXPR
