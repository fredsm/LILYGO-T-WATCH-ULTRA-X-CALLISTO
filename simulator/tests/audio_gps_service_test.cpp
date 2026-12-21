#include "../../src/audio_manager.h"
#include "../../src/gps_snapshot.h"
#include "../../src/gps_aiding.h"
#include "../../src/gps_aga_protocol.h"
#include "../../src/gps_dbd_protocol.h"
#include "../../src/gps_external_protocol.h"
#include "../../src/gps_orbit.h"
#include "../../src/gps_orbit_monitor.h"
#include "../../src/gps_history_policy.h"
#include "../../src/track_sampling.h"
#include "../../src/gps_nmea_diagnostics.h"
#include <cstdio>
#include "../../src/pcm_wav.h"
#include <cstdlib>
#include <thread>
#include <initializer_list>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
template<unsigned N>
constexpr bool feed_nav(gps_orbit::Monitor& monitor,uint8_t (&msg)[N],uint32_t now,bool corrupt=false){
    uint8_t a=0,b=0;
    for(unsigned i=2;i<N-2;++i){a+=msg[i];b+=a;}
    msg[N-2]=a;msg[N-1]=corrupt?uint8_t(b+1):b;
    bool published=false;
    for(unsigned i=0;i<N;++i){
        if(!monitor.feed(msg[i],now,published) || (published&&i!=N-1))return false;
    }
    return published;
}
constexpr bool monitor_vectors(){
    using namespace gps_orbit;
    Monitor m;
    uint8_t poll_frame[8]{};
    poll(false,poll_frame);
    if(poll_frame[3]!=0x60||poll_frame[6]!=0x61||poll_frame[7]!=0x24)return false;
    poll(true,poll_frame);
    if(poll_frame[3]!=0x34||poll_frame[6]!=0x35||poll_frame[7]!=0xa0)return false;
    uint8_t status[24]={0xb5,0x62,1,0x60,16,0,0,0,0,0,1,1};
    Grace grace;
    if(grace.wait(m.sample,0)||!feed_nav(m,status,10)||!grace.wait(m.sample,10))return false;
    status[11]=0;
    if(!feed_nav(m,status,1010)||!grace.wait(m.sample,1010))return false;
    if(!feed_nav(m,status,2010)||grace.wait(m.sample,2010))return false;
    status[11]=1;
    if(!feed_nav(m,status,3000)||!grace.wait(m.sample,3000))return false;
    if(!grace.wait(m.sample,17999)||grace.wait(m.sample,18000))return false;
    uint8_t db[46]={0xb5,0x62,1,0x34,38,0,0,0,0,0,1,5,0,0,
        0,1,0,0,0,0x41, 2,1,0,0,0,0x5e, 3,2,0,0,0,0x40,
        0,3,0,0,0,0x5f, 0,4,0,0,0,0x21};
    if(!feed_nav(m,db,4000)||m.sample.coverage.count()!=2||m.sample.available.count()!=3||!m.sample.available.contains(0,4))return false;
    auto prior=m.sample.coverage;
    m.reset();
    db[15]=2;
    if(feed_nav(m,db,5000,true)||m.sample.coverage_valid)return false;
    if(!feed_nav(m,db,6000)||m.sample.coverage.count(&prior)!=1)return false;
    db[11]=4; // valid checksum, inconsistent SV count
    return !feed_nav(m,db,7000) && m.sample.coverage_at==6000;
}
static_assert(monitor_vectors(),"Orbit status, grace period and retained satellites");
constexpr bool orbit_vectors(){
    using namespace gps_orbit;
    uint8_t command[33]{};
    request(true,command);
    const uint8_t expected[]={
        0xb5,0x62,6,0x8a,9,0,0,1,0,0,1,0,0x23,0x10,1,0xcf,0xc0,
        0xb5,0x62,6,0x8b,8,0,0,0,0,0,1,0,0x23,0x10,0xcd,0xeb
    };
    for(unsigned i=0;i<sizeof(expected);++i)if(command[i]!=expected[i])return false;
    request(false,command);
    if(command[14]!=0 || command[15]!=0xce || command[16]!=0xbf)return false;
    Decoder parser;
    const uint8_t on[]={0xb5,0x62,6,0x8b,9,0,1,0,0,0,1,0,0x23,0x10,1,0xd0,0xcd};
    const uint8_t off[]={0xb5,0x62,6,0x8b,9,0,1,0,0,0,1,0,0x23,0x10,0,0xcf,0xcc};
    const uint8_t other[]={0xb5,0x62,6,0x8b,9,0,1,0,0,0,2,0,0x23,0x10,1,0xd1,0xd2};
    const uint8_t nak[]={0xb5,0x62,5,0,2,0,6,0x8a,0x97,0xbc};
    for(auto c:command)if(parser.feed(c)!=Reply::None)return false;
    for(auto c:other)if(parser.feed(c)!=Reply::None)return false;
    for(unsigned i=0;i<16;++i)if(parser.feed(on[i])!=Reply::None)return false;
    if(parser.feed(0)!=Reply::None)return false; // checksum
    for(unsigned i=0;i<8;++i)parser.feed(on[i]);
    parser.reset(); // new receiver session
    for(unsigned i=8;i<17;++i)if(parser.feed(on[i])!=Reply::None)return false;
    Reply result=Reply::None;
    for(auto c:nak)result=parser.feed(c);
    if(result!=Reply::Rejected)return false;
    for(auto c:off)result=parser.feed(c);
    if(result!=Reply::Off)return false;
    for(auto c:on)result=parser.feed(c);
    return result==Reply::On;
}
static_assert(orbit_vectors(),"M10 orbit configuration and readback");
template<unsigned N>
void ubx_checksum(uint8_t (&frame)[N]){
    uint8_t a=0,b=0;for(unsigned i=2;i<N-2;++i){a+=frame[i];b+=a;}
    frame[N-2]=a;frame[N-1]=b;
}
void dbd_vectors(){
    using namespace gps_dbd;
    uint8_t poll_msg[8];poll(poll_msg);const auto a=poll_msg[6],b=poll_msg[7];ubx_checksum(poll_msg);CHECK(a==poll_msg[6]&&b==poll_msg[7]);
    uint8_t entry[172]={0xb5,0x62,0x13,0x80,164,0};
    entry[20]=0xb5;entry[21]=0x62;ubx_checksum(entry);
    uint8_t terminal[16]={0xb5,0x62,0x13,0x60,8,0,1,0,0,0x80,2,0,0,0};ubx_checksum(terminal);
    static Blob blob;
    Capture c;
    auto feed=[&](const uint8_t* p,unsigned n,uint32_t now){for(unsigned i=0;i<n;++i)c.feed(p[i],now);};
    c.start(blob.data,capacity);
    feed(entry,80,10);feed(entry+80,92,20);
    uint8_t unrelated[20]={0xb5,0x62,1,0x34,12,0,0xb5,0x62,0x13,0x80};ubx_checksum(unrelated);
    feed(unrelated,sizeof(unrelated),30);CHECK(c.progress.count==1);
    feed(entry,sizeof(entry),40);feed(terminal,sizeof(terminal),50);
    CHECK(c.progress.state==CaptureState::Complete&&c.progress.count==2&&c.progress.bytes==344);
    blob.h=Header{};blob.h.identity.verified=3;blob.h.identity.uid[0]=5;blob.h.identity.firmware=77;
    blob.h.coverage.sv[0]=1;blob.h.utc=1800000000;blob.h.uncertainty=5;
    blob.h.bytes=c.progress.bytes;blob.h.count=c.progress.count;
    CHECK(valid(blob,sizeof(Header)+344));CHECK(!valid(blob,sizeof(Header)+343));
    CHECK(eligible(blob.h,blob.h.identity,blob.h.utc+max_age-10,5));
    // Provider-only coverage is usable for backup even before the receiver
    // has created any autonomous estimates. Stale coverage must not suppress restore.
    gps_orbit::Observation observation;
    observation.status_valid=observation.coverage_valid=observation.enabled=true;
    observation.status_at=observation.coverage_at=100;
    observation.available.sv[0]=1;
    CHECK(capture_ready(observation,100)&&retained(blob.h,observation,100));
    CHECK(!capture_ready(observation,6600)&&!retained(blob.h,observation,15100));
    observation.busy=true;CHECK(!capture_ready(observation,100));
    observation.available.sv[0]=2;CHECK(!retained(blob.h,observation,100));
    // Preserve an interrupted publication and an eligible previous cache.
    CHECK(gps_aga::recover_stage(false,false,false,false,true,true));
    CHECK(gps_aga::recover_stage(true,false,true,false,true,true));
    CHECK(!gps_aga::recover_stage(true,true,false,false,true,true));
    CHECK(!gps_aga::recover_stage(false,false,true,true,true,true));
    CHECK(gps_aga::rotate_primary(true,true,true));
    CHECK(!gps_aga::rotate_primary(true,false,true));
    CHECK(!gps_aga::rotate_primary(false,false,false));
    CHECK(gps_aga::m10q_predictive_supported(0)&&gps_aga::m10q_predictive_supported(2)&&gps_aga::m10q_predictive_supported(6));
    CHECK(!gps_aga::m10q_predictive_supported(3)&&!gps_aga::m10q_predictive_supported(5));
    CHECK(!eligible(blob.h,blob.h.identity,blob.h.utc+max_age-9,5));
    CHECK(!eligible(blob.h,blob.h.identity,blob.h.utc-1,5));
    auto other=blob.h.identity;other.uid[0]++;CHECK(!eligible(blob.h,other,blob.h.utc,5));
    other=blob.h.identity;other.firmware++;CHECK(!eligible(blob.h,other,blob.h.utc,5));
    blob.h.count=1;CHECK(!valid(blob,sizeof(Header)+344));blob.h.count=2;
    blob.data[7]^=1;CHECK(!valid(blob,sizeof(Header)+344));blob.data[7]^=1;
    c.start(blob.data,capacity);feed(entry,sizeof(entry),60);feed(terminal,sizeof(terminal),61);
    CHECK(c.progress.state==CaptureState::Failed); // terminal count mismatch
    c.start(blob.data,171);feed(entry,sizeof(entry),70);CHECK(c.progress.state==CaptureState::Failed);
    c.start(blob.data,capacity);entry[170]^=1;feed(entry,sizeof(entry),80);CHECK(c.progress.state==CaptureState::Failed);entry[170]^=1;
    c.start(blob.data,capacity);feed(entry,12,90);feed(entry+12,sizeof(entry)-12,1000);CHECK(c.progress.state==CaptureState::Failed);
    c.start(blob.data,capacity);feed(entry,sizeof(entry),1100);c.stop();feed(terminal,sizeof(terminal),1200);
    CHECK(c.progress.state==CaptureState::Idle);
    c.start(blob.data,capacity);terminal[10]=0;ubx_checksum(terminal);feed(terminal,sizeof(terminal),1300);CHECK(c.progress.state==CaptureState::Failed);
}
void aid_ack_vectors(const uint8_t (&timeAid)[32],const uint8_t (&posAid)[28]){
    using namespace gps_aiding;
    uint8_t cfg[17];enable_ack_frame(cfg);
    const uint8_t key[]={0x25,0,0x11,0x10};
    CHECK(cfg[2]==6&&cfg[3]==0x8a&&cfg[4]==9&&cfg[7]==1&&cfg[14]==1);
    CHECK(!memcmp(cfg+10,key,sizeof(key)));
    const uint8_t cfg_a=cfg[15],cfg_b=cfg[16];ubx_checksum(cfg);
    CHECK(cfg_a==cfg[15]&&cfg_b==cfg[16]);
    Signature timeSig,posSig;
    CHECK(signature(timeAid,sizeof(timeAid),timeSig)&&signature(posAid,sizeof(posAid),posSig));
    CHECK(!(timeSig==posSig)&&timeSig.id==0x40&&timeSig.start[0]==0x10&&posSig.start[0]==1);
    uint8_t raw[16]={0xb5,0x62,0x13,0x60,8,0,1,0,0,0x40,0x10,0,0,0x80};
    ubx_checksum(raw);
    AckDecoder decoder;Ack ack;
    auto feed=[&](const uint8_t* bytes,unsigned size,uint32_t at){
        unsigned count=0;
        for(unsigned i=0;i<size;++i)if(decoder.feed(bytes[i],at,ack))++count;
        return count;
    };
    CHECK(!feed(raw,8,10));CHECK(feed(raw+8,8,20)==1);
    CHECK(ack.result==Result::Accepted&&ack.message==timeSig&&ack.reason==0);
    CHECK(!(ack.message==posSig));
    raw[6]=0;raw[8]=5;ubx_checksum(raw);
    CHECK(feed(raw,sizeof(raw),30)==1&&ack.result==Result::Rejected&&ack.reason==5);
    raw[15]^=1;CHECK(!feed(raw,sizeof(raw),40));raw[15]^=1;
    // A complete ACK inside an unrelated UBX payload must not be interpreted.
    uint8_t outer[24]={0xb5,0x62,1,0x34,16,0};
    memcpy(outer+6,raw,sizeof(raw));ubx_checksum(outer);
    CHECK(!feed(outer,sizeof(outer),50));
    CHECK(!feed(raw,8,60));CHECK(!feed(raw+8,8,1000)); // stale input
    CHECK(feed(raw,sizeof(raw),1010)==1);
    raw[7]=1;ubx_checksum(raw);CHECK(!feed(raw,sizeof(raw),1020)); // unknown version
    uint8_t invalid[32];memcpy(invalid,timeAid,sizeof(invalid));invalid[15]^=1;
    CHECK(!signature(invalid,sizeof(invalid),timeSig));
    CHECK(!signature(timeAid,sizeof(timeAid)-1,timeSig));
    CHECK(!signature(cfg,sizeof(cfg),timeSig));
}
int main(){
    {
        using namespace gps_external;
        const char json_text[]="{\"version\":1,\"latitude\":35.5,\"longitude\":-80.8,\"accuracy_m\":4.2,\"timestamp\":\"2026-12-18T14:30:00Z\",\"valid\":true,\"speed_mps\":2}";
        Reading r;int64_t utc=0;CHECK(iso("2026-12-18T14:30:00Z",utc));
        CHECK(json(json_text,sizeof(json_text)-1,r)&&r.fix.external&&r.fix.satellites==0);
        CHECK(stamp(r,utc+3,10000,30000)&&r.fix.fix_ms==7000&&r.fix.navigation_ready(10000));
        CHECK(!r.fix.navigation_ready(37000));
        CHECK(!stamp(r,utc+30,10000,30000)&&!stamp(r,utc-3,10000,30000));
        GpsSnapshot native;native.valid=true;native.satellites=6;native.fix_ms=10000;
        CHECK(!select(Mode::Hybrid,native,r.fix,10000).external);
        CHECK(select(Mode::External,native,r.fix,10000).external);
        CHECK(select(Mode::Hybrid,GpsSnapshot{},r.fix,10000).external);
        CHECK(!select(Mode::External,native,r.fix,40000).valid);
        const char duplicate[]="{\"version\":1,\"latitude\":35,\"latitude\":36,\"longitude\":0,\"accuracy_m\":5,\"timestamp\":\"2026-12-18T14:30:00Z\",\"valid\":true}";
        CHECK(!json(duplicate,sizeof(duplicate)-1,r));
        CHECK(!iso("2026-02-29T14:30:00Z",utc));
        // Assemble checksummed RMC and matching GGA without relying on
        // external test services. GGA HDOP is not a metre estimate.
        char stream[400];size_t used=0;
        for(auto sentence:{"GPRMC,143000,A,3530.000,N,08048.000,W,1.0,90.0,181226,,","GPGGA,143000,3530.000,N,08048.000,W,1,08,1.0,245.0,M,0,M,,"}){
            unsigned sum=0;for(auto p=sentence;*p;++p)sum^=uint8_t(*p);
            used+=std::snprintf(stream+used,sizeof(stream)-used,"$%s*%02X\n",sentence,sum);
        }
        CHECK(nmea(stream,used,r)&&r.fix.satellites==8&&!r.fix.accuracy_valid);
        CHECK(stamp(r,r.utc,1000,30000)&&r.fix.navigation_ready(1000));
        stream[10]^=1;CHECK(!nmea(stream,used,r));
    }
    {
        uint8_t frame[gps_aga::frame_size]={0xb5,0x62,0x13,0x20,76,0,0,0,12,0,28,2,29};
        ubx_checksum(frame);tm day{};day.tm_year=128;day.tm_mon=1;day.tm_mday=29;
        CHECK(gps_aga::validate(frame,sizeof(frame),&day));
        day.tm_mday=28;CHECK(!gps_aga::validate(frame,sizeof(frame),&day));
        CHECK(!gps_aga::validate(frame,sizeof(frame)-1));
        frame[13]^=1;CHECK(!gps_aga::validate(frame,sizeof(frame)));frame[13]^=1;
        frame[3]=0x80;ubx_checksum(frame);CHECK(!gps_aga::validate(frame,sizeof(frame)));
        frame[3]=0x20;frame[10]=27;ubx_checksum(frame);CHECK(!gps_aga::validate(frame,sizeof(frame)));
        frame[10]=28;frame[9]=3;ubx_checksum(frame);CHECK(gps_aga::validate(frame,sizeof(frame)));
        day.tm_mday=29;CHECK(!gps_aga::validate(frame,sizeof(frame),&day));
        frame[8]=63;ubx_checksum(frame);CHECK(gps_aga::validate(frame,sizeof(frame)));
        frame[8]=64;ubx_checksum(frame);CHECK(!gps_aga::validate(frame,sizeof(frame)));
        frame[8]=1;frame[9]=5;ubx_checksum(frame);CHECK(!gps_aga::validate(frame,sizeof(frame)));
        uint8_t dbd[20]={0xb5,0x62,0x13,0x80,12,0};
        ubx_checksum(dbd);CHECK(gps_aga::dbd_frame(dbd,sizeof(dbd)));
        CHECK(!gps_aga::validate(dbd,sizeof(dbd)));
        dbd[7]^=1;CHECK(!gps_aga::dbd_frame(dbd,sizeof(dbd)));
        CHECK(gps_aga::max_bytes>=3*84*(32+36+63+32));
        uint32_t quota=0,next=0;day.tm_mday=29;
        CHECK(gps_aga::reserve_daily(quota,day,next)&&(next&3)==1);quota=next;
        CHECK(gps_aga::reserve_daily(quota,day,next)&&(next&3)==2);quota=next;
        CHECK(!gps_aga::reserve_daily(quota,day,next));
        day.tm_mday=28;CHECK(!gps_aga::reserve_daily(quota,day,next));
        day.tm_mday=29;day=gps_aga::following_day(day);CHECK(day.tm_mon==2&&day.tm_mday==1);
        CHECK(gps_aga::reserve_daily(quota,day,next)&&(next&3)==1);
        CHECK(!gps_aga::reserve_daily(UINT32_MAX,day,next));
        day.tm_mon=11;day.tm_mday=31;day=gps_aga::following_day(day);CHECK(day.tm_year==129&&day.tm_mon==0&&day.tm_mday==1);
        CHECK(gps_aga::chipcode_valid("ABCDEFGHIJKLMNOPQRSTUVWXY+/="));
        CHECK(!gps_aga::chipcode_valid("short")&&!gps_aga::chipcode_valid("ABCDEFGHIJKLMNOPQRSTUVWXY?/= "));
        gps_orbit::Coverage coverage;coverage.sv[2]=uint64_t(1)<<62;
        CHECK(coverage.contains(3,63)&&!coverage.contains(3,64)&&!coverage.contains(2,63)&&!coverage.contains(3,0)&&!coverage.contains(5,63));
    }
    dbd_vectors();
    CHECK(orbit_vectors());
    CHECK(monitor_vectors());
    gps_orbit::Monitor idmon;
    uint8_t ver[138]={0xb5,0x62,0x0a,4,130,0};
    memcpy(ver+6,"ROM SPG 5.10 (7b202e)",21);
    memcpy(ver+36,"000A0000",8);
    memcpy(ver+46,"FWVER=SPG 5.10",14);
    memcpy(ver+76,"PROTVER=34.10",13);
    memcpy(ver+106,"MOD=MAX-M10S",12);
    uint8_t uid[18]={0xb5,0x62,0x27,3,10,0,2,0,0,0,1,2,3,4,5,6};
    CHECK(!feed_nav(idmon,ver,100,true)&&!idmon.sample.identity.complete());
    CHECK(!idmon.sample.version.software[0]);
    CHECK(feed_nav(idmon,ver,101)&&idmon.sample.identity.verified==1);
    CHECK(!strcmp(idmon.sample.version.software,"ROM SPG 5.10 (7b202e)"));
    CHECK(!strcmp(idmon.sample.version.hardware,"000A0000"));
    CHECK(!strcmp(idmon.sample.version.firmware,"SPG 5.10"));
    CHECK(!strcmp(idmon.sample.version.protocol,"34.10"));
    CHECK(!strcmp(idmon.sample.version.model,"MAX-M10S"));
    gps_orbit::RegistrationFrames registration;
    idmon.copy_registration(registration);CHECK(!registration.complete());
    CHECK(registration.mon_size==sizeof(ver)&&!memcmp(registration.mon,ver,sizeof(ver)));
    CHECK(!feed_nav(idmon,uid,102,true)&&idmon.sample.identity.verified==1);
    CHECK(feed_nav(idmon,uid,103)&&idmon.sample.identity.complete());
    idmon.copy_registration(registration);CHECK(registration.complete());
    CHECK(!memcmp(registration.uid,uid,sizeof(uid)));
    char body[gps_orbit::RegistrationFrames::json_capacity];
    CHECK(registration.json(body,sizeof(body))&&strstr(body,"\"token\": \"YOUR_ZTP_TOKEN\"")&&
          strstr(body,"B56227030A0002000000010203040506")&&strstr(body,"B5620A048200"));
    CHECK(!registration.json(body,sizeof(body)-1));
    // Corrupt update does not replace published display data.
    ver[6]='X';CHECK(!feed_nav(idmon,ver,103,true)&&!strcmp(idmon.sample.version.software,"ROM SPG 5.10 (7b202e)"));
    auto identity=idmon.sample.identity;
    uid[15]=7;CHECK(feed_nav(idmon,uid,104)&&!identity.matches(idmon.sample.identity));
    idmon.reset();CHECK(!idmon.sample.identity.complete()&&!idmon.sample.version.hardware[0]);
    uint8_t identity_poll[8];gps_orbit::identity_poll(true,identity_poll);
    CHECK(identity_poll[6]==0x2a&&identity_poll[7]==0xa5);
    CHECK(gps_aiding::uncertainty_cm(0,2000)==200000);
    CHECK(gps_aiding::uncertainty_cm(9996)>0&&gps_aiding::uncertainty_cm(9997)==0);

    tm utc{};utc.tm_year=126;utc.tm_mon=11;utc.tm_mday=15;uint8_t timeAid[32],posAid[28];
    CHECK(gps_aiding::time_frame(utc,timeAid)&&timeAid[0]==0xb5&&timeAid[6]==0x10&&timeAid[9]==0x80&&timeAid[10]==0xea&&timeAid[11]==7&&timeAid[22]==30);
    CHECK(gps_aiding::position_frame(35,-80,posAid,100000)&&posAid[6]==1&&posAid[4]==20);
    CHECK(gps_aiding::uncertainty_cm(0)==100000 && gps_aiding::uncertainty_cm(900)==27100000);
    CHECK(gps_aiding::uncertainty_cm(UINT32_MAX)==0 && gps_aiding::uncertainty_cm(10000)==0);
    CHECK(gps_aiding::position_frame(35,-80,posAid,100000)&&posAid[22]==0xa0&&posAid[23]==0x86&&posAid[24]==1&&posAid[25]==0);
    for(auto p:{timeAid,posAid}){unsigned n=p[4];uint8_t a=0,b=0;for(unsigned i=2;i<n+6;++i){a+=p[i];b+=a;}CHECK(p[n+6]==a&&p[n+7]==b);}
    CHECK(!gps_aiding::position_frame(91,0,posAid,100000));CHECK(!gps_aiding::recent_sync(-1,true)&&!gps_aiding::recent_sync(0,false)&&gps_aiding::recent_sync(60,true));
    CHECK(gps_aiding::recent_position(1800086400,1800000000)&&!gps_aiding::recent_position(1800086401,1800000000));
    aid_ack_vectors(timeAid,posAid);
    CHECK(gps_aiding::recent_sync(2592000,true)&&!gps_aiding::recent_sync(2592001,true));
    CHECK(gps_aiding::time_uncertainty(0)==5&&gps_aiding::time_uncertainty(2592000)==265);
    CHECK(gps_aiding::time_frame(utc,timeAid,116)&&timeAid[22]==116&&timeAid[23]==0);
    uint8_t h[44];
    auto word=[&](int off){return uint32_t(h[off]) | uint32_t(h[off+1])<<8 |
        uint32_t(h[off+2])<<16 | uint32_t(h[off+3])<<24;};
    pcm_wav_header(h,0);
    CHECK(!memcmp(h,"RIFF",4) && word(4)==36 && word(40)==0);
    pcm_wav_header(h,32000);
    CHECK(word(4)==32036 && word(40)==32000 && word(24)==16000 && word(28)==32000);
    CHECK(!memcmp(h+8,"WAVEfmt ",8) && !memcmp(h+36,"data",4) && h[20]==1 && h[22]==1 && h[32]==2 && h[34]==16);
    CHECK(audio_idle());
    auto recorder=audio_acquire(AudioClient::Recorder);
    CHECK(recorder && !audio_idle());
    auto speaker=audio_acquire(AudioClient::Chime);
    CHECK(speaker && speaker!=recorder);
    std::thread other([]{CHECK(!audio_acquire(AudioClient::WakeWord));CHECK(!audio_acquire(AudioClient::Chime));});
    other.join();
    audio_release(AudioClient::WakeWord,recorder);CHECK(!audio_idle());
    audio_suspend(true);
    audio_release(AudioClient::Recorder,recorder);
    CHECK(!audio_acquire(AudioClient::Recorder));
    audio_release(AudioClient::Chime,speaker);
    CHECK(audio_idle());
    audio_suspend(false);
    auto wake=audio_acquire(AudioClient::WakeWord);
    CHECK(wake && wake!=recorder);
    audio_release(AudioClient::WakeWord,recorder);
    CHECK(audio_stats().mic==AudioClient::WakeWord);
    audio_note_io(true,true,150);
    audio_note_io(true,false,200);
    audio_note_io(false,false,80);
    audio_note_buffer(4096,0);audio_note_buffer(1024,512);
    audio_note_sd(12000);
    auto a=audio_stats();
    CHECK(a.sessions==3 && a.completed==2 && a.rejected==3);
    CHECK(a.read_errors==1 && a.write_errors==1 && a.max_read_us==200);
    CHECK(a.buffer_peak==4096 && a.dropped_bytes==512 && a.max_sd_us==12000);
    audio_release(AudioClient::WakeWord,wake);CHECK(audio_idle());

    auto assist=audio_acquire(AudioClient::Assist);
    CHECK(assist&&!audio_acquire(AudioClient::Recorder));
    int16_t samples[16]{};size_t count=99;
    CHECK(!audio_read_pcm(AudioClient::Recorder,assist,samples,sizeof(samples),&count)&&count==0);
    CHECK(audio_read_pcm(AudioClient::Assist,assist,samples,sizeof(samples),&count)&&count==sizeof(samples));
    audio_release(AudioClient::Assist,assist);
    CHECK(!audio_read_pcm(AudioClient::Assist,assist,samples,sizeof(samples),&count));
    auto playback=audio_acquire(AudioClient::Playback);
    CHECK(playback&&audio_enable_speaker(AudioClient::Playback,playback));
    CHECK(audio_configure_speaker(AudioClient::Playback,playback,16000));
    CHECK(audio_write_pcm(AudioClient::Playback,playback,samples,sizeof(samples),&count)&&count==sizeof(samples));
    audio_release(AudioClient::Playback,playback);
    CHECK(!audio_idle()&&!audio_acquire(AudioClient::Chime));
    audio_service();CHECK(audio_idle());

    GpsNmeaDiagnostics::SatelliteTable satellite_table;
    GpsNmeaDiagnostics diag(&satellite_table);
    GpsNmeaDiagnostics without_table; // emulate unavailable optional PSRAM
    diag.reset(100);without_table.reset(100);
    CHECK(diag.has_satellite_table()&&!without_table.has_satellite_table());
    auto nmea=[&](const char* text,uint32_t now){
        uint8_t sum=0;diag.feed('$',now);without_table.feed('$',now);
        for(const char* p=text;*p;++p){sum^=uint8_t(*p);diag.feed(*p,now);without_table.feed(*p,now);}
        char end[8];snprintf(end,sizeof(end),"*%02X\r\n",unsigned(sum));
        for(const char* p=end;*p;++p){diag.feed(*p,now);without_table.feed(*p,now);}
    };
    nmea("GPGGA,120000,3500.0,N,08000.0,W,1,08,0.9,100.0,M,0,M,,",1100);
    nmea("GPGSA,A,3,01,02,03,04,,,,,,,,,1.1,0.9,0.8",1100);
    nmea("GPGSV,2,1,05,01,30,100,40,02,20,200,35,03,10,300,20,04,50,030,45",1100);
    CHECK(!diag.details(1100).visible_valid);
    nmea("GPGSV,2,2,05,05,10,050,25",1100);
    auto gd=diag.details(1100);
    CHECK(gd.visible_valid&&gd.visible==5&&gd.signal_count==5&&gd.signals[0].prn==4);
    CHECK(gd.fix_known&&gd.quality==1&&gd.used==8&&gd.ttff_ms==1000&&gd.hdop_valid);
    auto lean=without_table.details(1100);
    CHECK(!lean.visible_valid&&lean.signal_count==0&&lean.fix_known&&lean.quality==gd.quality&&lean.used==gd.used&&lean.fix_type==gd.fix_type&&lean.ttff_ms==gd.ttff_ms&&lean.hdop_valid&&lean.hdop==gd.hdop);
    nmea("GPGST,120000,1,1,1,0,3,4,5",1200);
    CHECK(diag.details(1200).accuracy_valid&&diag.details(1200).accuracy_m==5);
    CHECK(without_table.details(1200).accuracy_valid&&without_table.details(1200).accuracy_m==5);
    CHECK(!diag.fix_details(6100).fix_known);
    CHECK(!diag.fix_details(6100).accuracy_valid);
    CHECK(diag.details(6100).visible_valid);
    nmea("GPGSV,1,1,01,01,30,100,42,1",1200);
    CHECK(diag.details(1200).visible==5);
    CHECK(!diag.details(12000).fix_known&&!diag.details(12000).visible_valid);
    diag.reset(13000);CHECK(diag.details(13000).ttff_ms==UINT32_MAX&&!diag.details(13000).visible_valid);
    // Independent recording deadline uses an unrecorded earlier fix once,
    // preserving its acquisition time even if the receiver loses its fix.
    TrackSampler sample;sample.begin(1000,5000);
    GpsSnapshot track;track.valid=true;track.satellites=4;track.lat=35;track.lon=-80;track.fix_ms=1000;
    sample.offer(track,1000,1800000000);CHECK(sample.due(1000,5000)&&sample.split);sample.recorded(1000);
    track.fix_ms=3000;track.lat+=0.001;sample.offer(track,4000,1800000003);CHECK(!sample.due(4000,5000));
    auto no_fix=track;no_fix.valid=false;sample.offer(no_fix,6000,1800000005);
    CHECK(sample.due(6000,5000)&&sample.utc==1800000002&&!sample.split);sample.recorded(6000);
    sample.offer(no_fix,11000,1800000010);CHECK(!sample.due(11000,5000));
    track.fix_ms=19000;sample.offer(track,19000,1800000018);CHECK(sample.due(19000,5000)&&sample.split);sample.recorded(19000);
    sample.discontinuity();sample.offer(track,24000,1800000023);CHECK(!sample.due(24000,5000));
    track.fix_ms=24100;sample.offer(track,24100,1800000023);CHECK(sample.due(24100,5000)&&sample.split);
    // External candidates must not outlive source authorization/freshness.
    track.external=true;track.external_max_age_ms=1000;track.accuracy_valid=true;track.accuracy_m=5;track.fix_ms=25000;
    sample.offer(track,25000,1800000024);CHECK(sample.available&&sample.split);
    sample.offer(track,26000,1800000025);CHECK(!sample.available);
    GpsHistoryData history,next;GpsHistoryPolicy hp;GpsHistoryRecord hr;
    hr.lat=35;hr.lon=-80;hr.utc=1800000000;hr.satellites=8;
    CHECK(hp.propose(history,hr,1000,false,next)&&next.count==1);history=next;hp.committed(1000);
    CHECK(!hp.propose(history,hr,62000,false,next));
    hr.utc+=60;hr.lat+=0.002;
    CHECK(!hp.propose(history,hr,2000,false,next));
    CHECK(hp.propose(history,hr,62000,false,next)&&next.count==1);history=next;hp.committed(62000);
    hr.utc+=300;CHECK(hp.propose(history,hr,362000,false,next)&&next.count==1);history=next;hp.committed(362000);
    for(unsigned i=0;i<12;++i){hr.utc+=60;hr.lat+=0.002;CHECK(hp.propose(history,hr,422000+i*60000,false,next));history=next;hp.committed(422000+i*60000);}
    CHECK(history.count==1&&history.records[0].lat==hr.lat);
    history.enabled=0;hr.utc+=60;CHECK(!hp.propose(history,hr,1500000,true,next));
    GpsSnapshot quality;quality.valid=true;quality.lat=35;quality.lon=-80;quality.fix_ms=100;quality.satellites=8;
    CHECK(quality.quality(100)==GpsFixQuality::Usable&&quality.navigation_ready(100));
    CHECK(!quality.navigation_ready(5100));
    quality.satellites=3;CHECK(!quality.navigation_ready(100));quality.satellites=8;
    quality.receiver_fix_known=true;quality.receiver_quality=1;quality.fix_type=3;quality.hdop_valid=true;quality.hdop=1;
    CHECK(quality.quality(100)==GpsFixQuality::Good);
    CHECK(quality.quality(5100)==GpsFixQuality::Stale);
    quality.hdop=6;CHECK(quality.quality(100)==GpsFixQuality::Weak);
    quality.receiver_quality=0;CHECK(!quality.fresh(100,5000)&&quality.quality(100)==GpsFixQuality::Unavailable);
    quality.receiver_quality=1;quality.fix_type=1;CHECK(!quality.fresh(100,5000));
    quality.fix_type=2;CHECK(quality.quality(100)==GpsFixQuality::Weak);
    gps_snapshot_session(1,true);
    GpsSnapshot f;f.valid=true;f.lat=35.5;f.lon=-80.5;f.fix_ms=UINT32_MAX-20;
    CHECK(gps_snapshot_publish(1,f));
    CHECK(gps_snapshot().fresh(10,32) && !gps_snapshot().fresh(10,31));
    gps_snapshot_session(2,false);
    CHECK(!gps_snapshot().valid && !gps_snapshot_publish(1,f));
    CHECK(gps_snapshot_last_known().valid&&gps_snapshot_last_known().lat==35.5&&gps_snapshot_last_known().lon==-80.5);
    gps_snapshot_session(3,true);
    CHECK(!gps_snapshot_publish(1,f) && !gps_snapshot().valid);
    CHECK(gps_snapshot_publish(3,f) && gps_snapshot().lat==35.5);
    GpsSnapshot invalid;CHECK(gps_snapshot_publish(3,invalid));CHECK(!gps_snapshot().valid&&gps_snapshot_last_known().lat==35.5);
    invalid.valid=true;invalid.lat=100;CHECK(gps_snapshot_publish(3,invalid));CHECK(gps_snapshot_last_known().lat==35.5);
    CHECK(gps_snapshot_publish(3,f));
    // The Maps cache accepts three satellites, but does not overwrite the
    // accepted position on a weak/no-fix sample or a receiver restart.
    auto map_fix=f;map_fix.satellites=3;CHECK(gps_snapshot_publish(3,map_fix));
    CHECK(gps_snapshot_map_last_known().valid&&gps_snapshot_map_last_known().satellites==3);
    map_fix.satellites=2;map_fix.lat=36;CHECK(gps_snapshot_publish(3,map_fix));
    CHECK(gps_snapshot_last_known().lat==36&&gps_snapshot_map_last_known().lat==35.5);
    map_fix.satellites=5;map_fix.receiver_fix_known=true;map_fix.receiver_quality=0;
    CHECK(gps_snapshot_publish(3,map_fix)&&gps_snapshot_map_last_known().lat==35.5);
    gps_snapshot_session(4,false);CHECK(!gps_snapshot().valid&&gps_snapshot_map_last_known().lat==35.5);
    gps_snapshot_session(3,true);CHECK(gps_snapshot_publish(3,f));
    std::thread reader([]{for(int i=0;i<1000;++i){auto v=gps_snapshot();CHECK(!v.valid || (v.lat==35.5 && v.lon==-80.5));}});
    for(int i=0;i<1000;++i){gps_snapshot_session(3,true);CHECK(gps_snapshot_publish(3,f));}
    reader.join();
}
