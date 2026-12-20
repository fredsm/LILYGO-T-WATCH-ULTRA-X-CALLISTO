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
    GPS_MONITOR_CONSTEXPR bool contains(unsigned gnss,unsigned satellite) const {
        const unsigned slot=gnss==0?0:gnss==2?1:gnss==3?2:gnss==6?3:4;
        return slot<4&&satellite>=1&&satellite<=64&&(sv[slot]&(uint64_t(1)<<(satellite-1)))!=0;
    }
};
// Live readbacks: MON-VER software/hardware fingerprint and SEC-UNIQID v2.
struct Identity {
    uint32_t firmware=0;
    uint8_t uid[6]{};
    uint8_t verified=0; // bit 0 version, bit 1 unique ID
    uint8_t reserved=0;
    GPS_MONITOR_CONSTEXPR bool complete() const {return verified==3;}
    GPS_MONITOR_CONSTEXPR bool matches(const Identity& other) const {
        if(!complete()||!other.complete()||firmware!=other.firmware)return false;
        for(unsigned i=0;i<6;++i)if(uid[i]!=other.uid[i])return false;
        return true;
    }
};
// Display-only, checksum-verified MON-VER fields. Keep them separate from
// Identity so the persistent receiver backup/checkpoint layout is unchanged.
struct ReceiverVersion {
    char software[31]{},hardware[11]{},firmware[31]{},protocol[31]{},model[31]{};
};
// Zero Touch Provisioning requires the original full UBX frames, not the
// decoded fields. Keep only these two bounded messages, in RAM only.
struct RegistrationFrames {
    uint8_t mon[528]{},uid[18]{};
    unsigned mon_size=0,uid_size=0;
    bool complete() const {return mon_size>=48&&mon_size<=sizeof(mon)&&uid_size==sizeof(uid);}
    static constexpr unsigned json_capacity=1200;
    unsigned json(char* out,unsigned cap) const {
        if(!complete()||!out||cap<json_capacity)return 0;
        unsigned n=0;
        auto literal=[&](const char* p){while(*p)out[n++]=*p++;};
        auto hex=[&](const uint8_t* p,unsigned size){constexpr char digits[]="0123456789ABCDEF";
            for(unsigned i=0;i<size;++i){out[n++]=digits[p[i]>>4];out[n++]=digits[p[i]&15];}};
        literal("{\n  \"token\": \"YOUR_ZTP_TOKEN\",\n  \"messages\": {\n    \"UBX-SEC-UNIQID\": \"");
        hex(uid,uid_size);literal("\",\n    \"UBX-MON-VER\": \"");hex(mon,mon_size);
        literal("\"\n  }\n}\n");out[n]=0;return n;
    }
};
struct Observation {
    Identity identity;
    ReceiverVersion version;
    Coverage coverage;
    Coverage available; // current ephemeris or known predictive/ autonomous orbit data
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
inline GPS_MONITOR_CONSTEXPR void identity_poll(bool unique,uint8_t (&out)[8]){
    out[0]=0xb5;out[1]=0x62;out[2]=unique?0x27:0x0a;out[3]=unique?3:4;
    out[4]=out[5]=0;out[6]=out[2]+out[3];out[7]=uint8_t(4*out[2]+3*out[3]);
}
// Streaming decoder. NAV-ORB may span several UART chunks. Accumulate only
// usable autonomous orbits, committing them after both checksums match.
class Monitor {
    Coverage pending,pending_available;
    ReceiverVersion pending_version;
    char extension[31]{};
    uint8_t raw[528]{};
    uint32_t last=0;
    unsigned index=0,length=0;
    uint8_t cls=0,id=0,a=0,b=0,gnss=0,sv=0,flags=0,status=0;
    uint32_t firmware=0;
    uint8_t uid[6]{};
    bool uid_nonzero=false;
    bool valid=false;
    GPS_MONITOR_CONSTEXPR void version_extension(){
        // MON-VER extension strings are fixed 30-byte records. Unknown
        // extensions are ignored; never construct a firmware version guess.
        const char* prefixes[]={"FWVER=","PROTVER=","MOD="};
        char* fields[]={pending_version.firmware,pending_version.protocol,pending_version.model};
        for(unsigned f=0;f<3;++f){
            unsigned n=0;while(prefixes[f][n]&&extension[n]==prefixes[f][n])++n;
            if(prefixes[f][n])continue;
            unsigned j=0;while(n<30&&extension[n])fields[f][j++]=extension[n++];
            fields[f][j]=0;return;
        }
    }
public:
    Observation sample;
    // Call only immediately after feed publishes a checksum-valid frame.
    void copy_registration(RegistrationFrames& frames) const {
        const unsigned n=length+8;
        if(cls==0x0a&&id==4&&n<=sizeof(frames.mon)){
            for(unsigned i=0;i<n;++i)frames.mon[i]=raw[i];frames.mon_size=n;
        }else if(cls==0x27&&id==3&&n==sizeof(frames.uid)){
            for(unsigned i=0;i<n;++i)frames.uid[i]=raw[i];frames.uid_size=n;
        }
    }
    GPS_MONITOR_CONSTEXPR void reset(){index=0;sample=Observation{};}
    GPS_MONITOR_CONSTEXPR bool feed(uint8_t c,uint32_t now,bool& published){
        published=false;
        if(index && uint32_t(now-last)>750)index=0;
        if(!index && c!=0xb5)return false;
        last=now;
        const unsigned i=index++;
        if(i<sizeof(raw))raw[i]=c;
        if(i==0){a=b=0;return true;}
        if(i==1){if(c!=0x62){index=0;return false;}return true;}
        if(i==2)cls=c;
        if(i==3)id=c;
        if(i==4)length=c;
        if(i==5){
            length+=unsigned(c)<<8;
            if(length>2048){index=0;return true;}
            valid=false;
            if(cls==1&&id==0x60)valid=length==16;
            else if(cls==1&&id==0x34){
                valid=length>=8&&length<=1538&&(length-8)%6==0;pending=Coverage{};pending_available=Coverage{};
            }else if(cls==0x0a&&id==4){
                valid=length>=40&&length<=520&&(length-40)%30==0;firmware=2166136261u;
                pending_version=ReceiverVersion{};
            }else if(cls==0x27&&id==3){valid=length==10;uid_nonzero=false;}
        }
        if(i>=6 && i==length+6){valid=valid&&c==a;return true;}
        if(i>=6 && i==length+7){
            index=0;
            if(!valid||c!=b)return true;
            if(cls==0x0a){
                sample.identity.firmware=firmware;sample.identity.verified|=1;
                sample.version=pending_version;
            }else if(cls==0x27){
                if(!uid_nonzero)return true;
                for(unsigned k=0;k<6;++k)sample.identity.uid[k]=uid[k];
                sample.identity.verified|=2;
            }else if(id==0x34){
                sample.coverage=pending;sample.available=pending_available;sample.coverage_at=now;sample.coverage_valid=true;
            }else{
                if(status || !sample.fresh(now) || !sample.enabled)sample.idle_samples=0;
                if(!status && sample.idle_samples<2)++sample.idle_samples;
                sample.status_at=now;sample.status_valid=true;sample.enabled=flags&1;sample.busy=status!=0;
            }
            published=true;return true;
        }
        a+=c;b+=a;
        if(i<6||!valid)return true;
        const unsigned offset=i-6;
        if(cls==0x0a){
            // MON-VER SW (30) + HW (10), not dynamic extension strings.
            if(offset<40)firmware=(firmware^c)*16777619u;
            if(offset==0&&!c)valid=false;
            const char display=c==0||(c>=32&&c<=126)?char(c):'?';
            if(offset<30)pending_version.software[offset]=display;
            else if(offset<40)pending_version.hardware[offset-30]=display;
            else{
                const unsigned j=(offset-40)%30;extension[j]=display;
                if(j==29)version_extension();
            }
        }else if(cls==0x27){
            if(offset==0)valid=c==2;
            if(offset>=4&&offset<10){uid[offset-4]=c;uid_nonzero=uid_nonzero||c!=0;}
        }else if(id==0x60){
            if(offset==4)flags=c;
            if(offset==5)status=c;
        }else if(offset==4)valid=c==1;
        else if(offset==5)valid=valid && length==8+6u*c;
        else if(offset>=8){
            switch((offset-8)%6){
                case 0:gnss=c;break;
                case 1:sv=c;break;
                case 3:{ // ephemeris with at least 15 minutes known remaining
                    unsigned slot=gnss==0?0:gnss==2?1:gnss==3?2:gnss==6?3:4;
                    if(slot<4&&sv>=1&&sv<=64&&((c>>5)==1||(c>>5)==2)&&(c&31)>1&&(c&31)<31)
                        pending_available.sv[slot]|=uint64_t(1)<<(sv-1);
                    break;
                }
                case 5:{
                    // GPS, Galileo, BeiDou, GLONASS. Usability 0 is expired, 31 unknown.
                    unsigned slot=gnss==0?0:gnss==2?1:gnss==3?2:gnss==6?3:4;
                    if(slot<4 && sv>=1 && sv<=64 && (c>>5)==2 && (c&31)>0 && (c&31)<31)
                        pending.sv[slot]|=uint64_t(1)<<(sv-1);
                    if(slot<4&&sv>=1&&sv<=64&&((c>>5)==1||(c>>5)==2)&&(c&31)>0&&(c&31)<31)
                        pending_available.sv[slot]|=uint64_t(1)<<(sv-1);
                    break;
                }
            }
        }
        return true;
    }
};
}
#undef GPS_MONITOR_CONSTEXPR
