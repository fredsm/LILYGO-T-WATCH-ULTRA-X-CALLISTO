#include "../../src/audio_manager.h"
#include "../../src/gps_snapshot.h"
#include "../../src/gps_history_policy.h"
#include "../../src/gps_nmea_diagnostics.h"
#include <cstdio>
#include "../../src/pcm_wav.h"
#include <cstdlib>
#include <thread>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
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

    GpsNmeaDiagnostics diag;
    diag.reset(100);
    auto nmea=[&](const char* text,uint32_t now){
        uint8_t sum=0;diag.feed('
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
    std::thread reader([]{for(int i=0;i<1000;++i){auto v=gps_snapshot();CHECK(!v.valid || (v.lat==35.5 && v.lon==-80.5));}});
    for(int i=0;i<1000;++i){gps_snapshot_session(3,true);CHECK(gps_snapshot_publish(3,f));}
    reader.join();
}
,now);
        for(const char* p=text;*p;++p){sum^=uint8_t(*p);diag.feed(*p,now);}
        char end[8];snprintf(end,sizeof(end),"*%02X\r\n",unsigned(sum));
        for(const char* p=end;*p;++p)diag.feed(*p,now);
    };
    nmea("GPGGA,120000,3500.0,N,08000.0,W,1,08,0.9,100.0,M,0,M,,",1100);
    nmea("GPGSA,A,3,01,02,03,04,,,,,,,,,1.1,0.9,0.8",1100);
    nmea("GPGSV,2,1,05,01,30,100,40,02,20,200,35,03,10,300,20,04,50,030,45",1100);
    CHECK(!diag.details(1100).visible_valid);
    nmea("GPGSV,2,2,05,05,10,050,25",1100);
    auto gd=diag.details(1100);
    CHECK(gd.visible_valid&&gd.visible==5&&gd.signal_count==5&&gd.signals[0].prn==4);
    CHECK(gd.fix_known&&gd.quality==1&&gd.used==8&&gd.ttff_ms==1000&&gd.hdop_valid);
    nmea("GPGST,120000,1,1,1,0,3,4,5",1200);
    CHECK(diag.details(1200).accuracy_valid&&diag.details(1200).accuracy_m==5);
    nmea("GPGSV,1,1,01,01,30,100,42,1",1200);
    CHECK(diag.details(1200).visible==5);
    CHECK(!diag.details(12000).fix_known&&!diag.details(12000).visible_valid);
    diag.reset(13000);CHECK(diag.details(13000).ttff_ms==UINT32_MAX&&!diag.details(13000).visible_valid);
    GpsHistoryData history,next;GpsHistoryPolicy hp;GpsHistoryRecord hr;
    hr.lat=35;hr.lon=-80;hr.utc=1800000000;hr.satellites=8;
    CHECK(hp.propose(history,hr,1000,false,next)&&next.count==1);history=next;hp.committed(1000);
    CHECK(!hp.propose(history,hr,62000,false,next));
    hr.utc+=60;hr.lat+=0.002;
    CHECK(!hp.propose(history,hr,2000,false,next));
    CHECK(hp.propose(history,hr,62000,false,next)&&next.count==2);history=next;hp.committed(62000);
    hr.utc+=300;CHECK(hp.propose(history,hr,362000,false,next)&&next.count==2);history=next;hp.committed(362000);
    for(unsigned i=0;i<12;++i){hr.utc+=60;hr.lat+=0.002;CHECK(hp.propose(history,hr,422000+i*60000,false,next));history=next;hp.committed(422000+i*60000);}
    CHECK(history.count==10&&history.records[0].lat==hr.lat);
    history.enabled=0;hr.utc+=60;CHECK(!hp.propose(history,hr,1500000,true,next));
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
    std::thread reader([]{for(int i=0;i<1000;++i){auto v=gps_snapshot();CHECK(!v.valid || (v.lat==35.5 && v.lon==-80.5));}});
    for(int i=0;i<1000;++i){gps_snapshot_session(3,true);CHECK(gps_snapshot_publish(3,f));}
    reader.join();
}
