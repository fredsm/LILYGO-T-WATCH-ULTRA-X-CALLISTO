#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

// Passive, checksum-validated NMEA diagnostics. No configuration commands,
// heap allocation, network requests or changes to the navigation fix policy.
struct GpsSignal {char talker[3]{};uint16_t prn=0;uint8_t cn0=0;};
struct GpsDetails {
    static constexpr unsigned max_signals=16;
    bool active=false,fix_known=false,hdop_valid=false,accuracy_valid=false,visible_valid=false;
    uint8_t fix_type=0,quality=0;
    uint16_t used=0,visible=0;
    float hdop=0,accuracy_m=0;
    uint32_t uptime_ms=0,ttff_ms=UINT32_MAX,checksum_errors=0;
    unsigned signal_count=0;
    GpsSignal signals[max_signals];
};
class GpsNmeaDiagnostics {
    static constexpr unsigned groups=12,per_group=32;
    struct Group {
        char talker[3]{};
        uint8_t signal=0,expected=0,next=0,count=0,reported=0;
        uint32_t at=0;
        bool complete=false;
        GpsSignal sats[per_group];
    };
    struct Mode {char talker[3]{};uint8_t system=0,type=0;uint32_t at=0;};
public:
    // Only GSV visibility/signal reporting needs this large optional table.
    // Its owner supplies storage before the parser starts; GGA, GSA, GST,
    // fix quality and TTFF never depend on it.
    struct SatelliteTable {Group entries[groups]{};};
private:
    SatelliteTable* satellites=nullptr;
    Mode modes[groups]{};
    char line[160]{};
    unsigned len=0;
    bool collecting=false;
    uint32_t start=0,gga_at=0,gst_at=0,first=UINT32_MAX,errors=0;
    bool has_gga=false,has_gst=false,has_hdop=false;
    uint8_t quality=0;
    uint16_t used=0;
    float hdop=0,accuracy=0;
    static int hex(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:c>='a'&&c<='f'?c-'a'+10:-1;}
    static bool number(const char* s,unsigned& v,unsigned max){
        if(!s||!*s)return false;
        v=0;for(;*s;++s){if(*s<'0'||*s>'9')return false;v=v*10+unsigned(*s-'0');if(v>max)return false;}return true;
    }
    static bool decimal(const char* s,float& v){
        if(!s||!*s)return false;char* end=nullptr;v=strtof(s,&end);
        return end&&!*end&&isfinite(v)&&v>=0;
    }
    static bool recent(uint32_t now,uint32_t at){return uint32_t(now-at)<10000;}
    static bool fix_recent(uint32_t now,uint32_t at){return uint32_t(now-at)<5000;}
    void parse(uint32_t now){
        char* star=strchr(line,'*');
        if(!star||strlen(star)!=3){++errors;return;}
        const int hi=hex(star[1]),lo=hex(star[2]);uint8_t sum=0;
        for(char* p=line; p<star; ++p)sum^=uint8_t(*p);
        if(hi<0||lo<0||sum!=uint8_t(hi*16+lo)){++errors;return;}
        *star=0;
        char* fields[24]{};unsigned n=1;fields[0]=line;
        for(char* p=line;*p;++p)if(*p==','){if(n>=24)return;*p=0;fields[n++]=p+1;}
        if(strlen(fields[0])!=5)return;
        const char* type=fields[0]+2;
        char talker[3]={line[0],line[1],0};
        if(!strcmp(type,"GGA")&&n>=9){
            unsigned q,s;
            if(!number(fields[6],q,8)||!number(fields[7],s,255))return;
            has_gga=true;gga_at=now;quality=uint8_t(q);used=uint16_t(s);
            has_hdop=decimal(fields[8],hdop);
            if(q&&first==UINT32_MAX&&*fields[2]&&*fields[4])first=now-start;
        }else if(!strcmp(type,"GST")&&n>=9){
            float lat,lon;
            if(decimal(fields[6],lat)&&decimal(fields[7],lon)){
                accuracy=sqrtf(lat*lat+lon*lon);has_gst=true;gst_at=now;
            }
        }else if(!strcmp(type,"GSA")&&n>=17){
            unsigned m,system=0;
            if(!number(fields[2],m,3)||m==0)return;
            if(n>=19)number(fields[18],system,255);
            Mode* slot=nullptr;
            for(auto& x:modes)if(x.talker[0]&&!strcmp(x.talker,talker)&&x.system==system){slot=&x;break;}
            if(!slot)for(auto& x:modes)if(!x.talker[0]||!recent(now,x.at)){slot=&x;break;}
            if(slot){memcpy(slot->talker,talker,3);slot->system=uint8_t(system);slot->type=uint8_t(m);slot->at=now;}
        }else if(!strcmp(type,"GSV")&&n>=4&&satellites){
            unsigned total,msg,visible;
            if(!number(fields[1],total,16)||!number(fields[2],msg,16)||!number(fields[3],visible,255)||!msg||msg>total)return;
            unsigned signal=0;
            const unsigned tail=(n-4)%4;
            if(tail>1)return;
            if(tail==1&&!number(fields[n-1],signal,255))return;
            Group* slot=nullptr;
            for(auto& x:satellites->entries)if(x.talker[0]&&!strcmp(x.talker,talker)&&x.signal==signal){slot=&x;break;}
            if(!slot&&msg==1)for(auto& x:satellites->entries)if(!x.talker[0]||!recent(now,x.at)){slot=&x;break;}
            if(!slot)return;
            if(msg==1){
                *slot=Group{};memcpy(slot->talker,talker,3);slot->signal=uint8_t(signal);
                slot->expected=uint8_t(total);slot->next=1;slot->reported=uint8_t(visible);
            }
            if(slot->next!=msg||slot->expected!=total){slot->complete=false;return;}
            slot->at=now;
            for(unsigned i=4;i+3<n-tail&&slot->count<per_group;i+=4){
                unsigned prn,cn=0;
                if(!number(fields[i],prn,999)||!prn)continue;
                number(fields[i+3],cn,99);
                auto& sat=slot->sats[slot->count++];
                memcpy(sat.talker,talker,3);sat.prn=uint16_t(prn);sat.cn0=uint8_t(cn);
            }
            ++slot->next;slot->complete=msg==total;
        }
    }
public:
    explicit GpsNmeaDiagnostics(SatelliteTable* table=nullptr):satellites(table){}
    // Initialization only, before either parser path can see this instance.
    void attach_satellite_table(SatelliteTable& table){satellites=&table;}
    bool has_satellite_table()const{return satellites!=nullptr;}
    void reset(uint32_t now){
        if(satellites)for(auto& x:satellites->entries)x=Group{};for(auto& m:modes)m=Mode{};
        len=0;collecting=false;start=now;gga_at=gst_at=0;first=UINT32_MAX;errors=0;
        has_gga=has_gst=has_hdop=false;quality=0;used=0;hdop=accuracy=0;
    }
    void feed(char c,uint32_t now){
        if(c=='$'){len=0;collecting=true;return;}
        if(!collecting)return;
        if(c=='\r'||c=='\n'){line[len]=0;collecting=false;parse(now);return;}
        if(c<32||c>126||len+1>=sizeof(line)){collecting=false;return;}
        line[len++]=c;
    }
    // Cheap fix metadata for the UART publish path; no satellite scan.
    GpsDetails fix_details(uint32_t now)const{
        GpsDetails d;d.active=true;d.uptime_ms=now-start;d.ttff_ms=first;d.checksum_errors=errors;
        if(has_gga&&fix_recent(now,gga_at)){
            d.fix_known=true;d.quality=quality;d.used=used;d.hdop_valid=has_hdop;d.hdop=hdop;
            if(quality)for(const auto& m:modes)if(m.talker[0]&&fix_recent(now,m.at)&&m.type>d.fix_type)d.fix_type=m.type;
        }
        if(d.quality&&has_gst&&fix_recent(now,gst_at)){d.accuracy_valid=true;d.accuracy_m=accuracy;}
        return d;
    }
    GpsDetails details(uint32_t now)const{
        auto d=fix_details(now);
        if(!satellites)return d;
        const auto& g=satellites->entries;
        // Deduplicate PRNs within the same talker across signal-ID groups.
        // Prefer the strongest signal. GN mixed-talker reports may overlap.
        for(unsigned i=0;i<groups;++i){
            const auto& a=g[i];if(!a.complete||!recent(now,a.at))continue;
            d.visible_valid=true;
            for(unsigned j=0;j<a.count;++j){
                const auto& sat=a.sats[j];bool earlier=false;uint8_t best=sat.cn0;
                for(unsigned k=0;k<groups;++k){
                    const auto& b=g[k];if(!b.complete||!recent(now,b.at)||strcmp(a.talker,b.talker))continue;
                    for(unsigned l=0;l<b.count;++l)if(b.sats[l].prn==sat.prn){
                        if(k<i||(k==i&&l<j))earlier=true;
                        if(b.sats[l].cn0>best)best=b.sats[l].cn0;
                    }
                }
                if(earlier)continue;
                ++d.visible;
                if(!best)continue;
                unsigned pos=0;while(pos<d.signal_count&&d.signals[pos].cn0>=best)++pos;
                if(pos>=GpsDetails::max_signals)continue;
                if(d.signal_count<GpsDetails::max_signals)++d.signal_count;
                for(unsigned k=d.signal_count-1;k>pos;--k)d.signals[k]=d.signals[k-1];
                d.signals[pos]=sat;d.signals[pos].cn0=best;
            }
        }
        return d;
    }
};

// Prevent accidentally reserving the GSV table in the always-resident core.
static_assert(sizeof(GpsNmeaDiagnostics)<=512,"GPS fix parser static RAM budget");
