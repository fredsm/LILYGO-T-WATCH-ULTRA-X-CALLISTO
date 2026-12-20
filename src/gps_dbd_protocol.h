#pragma once
#include "gps_aga_protocol.h"
#include "gps_orbit_monitor.h"
// Receiver-private UBX-MGA-DBD only. Never accepts an Internet/provider frame.
namespace gps_dbd {
constexpr unsigned capacity=48*1024, max_frame=172, max_age=3*86400;
constexpr uint32_t magic=0x31444244; // DBD1
struct Header {
    gps_orbit::Coverage coverage;
    gps_orbit::Identity identity;
    uint32_t tag=magic,utc=0,bytes=0,count=0,uncertainty=0;
};
static_assert(sizeof(Header)==64,"DBD header layout");
struct Blob {Header h;uint8_t data[capacity];};
inline unsigned length(const uint8_t* p,unsigned remaining){
    if(remaining<20)return 0;
    const unsigned n=8+unsigned(p[4])+256u*p[5];
    return n<=remaining&&gps_aga::dbd_frame(p,n)?n:0;
}
inline bool valid(const Blob& b,size_t size){
    if(size<sizeof(Header)||b.h.tag!=magic||!b.h.identity.complete()||!b.h.coverage.count()||
       b.h.utc<1577836800u||b.h.utc>=4102444800u||b.h.uncertainty>300||
       !b.h.bytes||b.h.bytes>capacity||size!=sizeof(Header)+b.h.bytes||!b.h.count)return false;
    unsigned pos=0,count=0;
    while(pos<b.h.bytes){const auto n=length(b.data+pos,b.h.bytes-pos);if(!n)return false;pos+=n;++count;}
    return count==b.h.count;
}
inline bool eligible(const Header& h,const gps_orbit::Identity& id,int64_t utc,unsigned uncertainty){
    return h.tag==magic&&h.identity.matches(id)&&h.utc>=1577836800u&&h.uncertainty<=300&&uncertainty<=300&&utc>=h.utc&&utc-h.utc+uncertainty+h.uncertainty<=max_age;
}
inline bool capture_ready(const gps_orbit::Observation& obs,uint32_t now){
    return obs.fresh(now)&&!obs.busy&&obs.enabled&&obs.coverage_valid&&
        uint32_t(now-obs.coverage_at)<=90000&&obs.available.count();
}
inline bool retained(const Header& h,const gps_orbit::Observation& obs,uint32_t now){
    return obs.coverage_valid&&uint32_t(now-obs.coverage_at)<15000&&
        obs.available.count(&h.coverage)==h.coverage.count();
}
enum class CaptureState:uint8_t { Idle, Receiving, Complete, Failed };
struct CaptureProgress {CaptureState state=CaptureState::Idle;unsigned bytes=0,count=0;};
// Only one capture per receiver session at a time. Complete UBX envelopes are
// consumed even when unrelated, so embedded sync patterns cannot become frames.
class Capture {
    uint8_t* dest=nullptr;unsigned cap=0,index=0,total=0;
    uint8_t frame[max_frame]{};
    uint8_t cls=0,id=0,a=0,b=0;
    bool relevant=false,good=false;
    uint32_t last=0;
public:
    CaptureProgress progress;
    void start(uint8_t* out,unsigned size){dest=out;cap=size;index=0;last=0;progress={};progress.state=CaptureState::Receiving;}
    void stop(){dest=nullptr;index=0;progress={};memset(frame,0,sizeof(frame));}
    void fail(){progress.state=CaptureState::Failed;dest=nullptr;index=0;}
    void feed(uint8_t c,uint32_t now){
        if(progress.state!=CaptureState::Receiving)return;
        if(index&&uint32_t(now-last)>750){fail();return;}last=now;
        if(!index){if(c==0xb5){index=1;frame[0]=c;}return;}
        const unsigned i=index++;
        if(i==1){if(c!=0x62){index=c==0xb5?1:0;return;}frame[1]=c;a=b=0;return;}
        if(i==2)cls=c;
        if(i==3)id=c;
        if(i==4)total=c;
        if(i==5){
            total+=256u*c+8;
            if(total>2056){fail();return;}
            relevant=cls==0x13&&(id==0x80||id==0x60);
            if(relevant&&((id==0x80&&(total<20||total>max_frame))||(id==0x60&&total!=16))){fail();return;}
        }
        if(i<sizeof(frame))frame[i]=c;
        if(i>=6&&i==total-2){good=c==a;return;}
        if(i>=7&&i==total-1){
            index=0;if(!relevant)return;
            if(!good||c!=b){fail();return;}
            if(id==0x80){
                if(!dest||total>cap-progress.bytes){fail();return;}
                memcpy(dest+progress.bytes,frame,total);progress.bytes+=total;++progress.count;
            }else if(frame[9]==0x80){
                const unsigned count=unsigned(frame[10])|(unsigned(frame[11])<<8)|(unsigned(frame[12])<<16)|(unsigned(frame[13])<<24);
                if(frame[6]!=1||frame[7]!=0||frame[8]!=0||!count||count!=progress.count){fail();return;}
                progress.state=CaptureState::Complete;dest=nullptr;
            }
            return;
        }
        a+=c;b+=a;
    }
};
inline void poll(uint8_t (&p)[8]){
    const uint8_t request[]={0xb5,0x62,0x13,0x80,0,0,0x93,0xcc};memcpy(p,request,8);
}
}

