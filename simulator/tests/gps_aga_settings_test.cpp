#include "../../src/gps_aga_settings.h"
#include "../../src/gps_aga_protocol.h"
#include "../../src/internal_flash_gate.h"
#include <FFat.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace gps_aga;
using namespace gps_aga::settings;
int main(){
    constexpr char a[]="/Settings/gps-aga-0.bin",b[]="/Settings/gps-aga-1.bin";
    sim::hardware.sd_ready=false; // migration and quota must not need an SD card
    State s;
    CHECK(load(s)==Result::Ok&&!s.sequence&&!s.config.enabled&&!s.quota&&sim_ffat_files.empty());
    Config old;old.enabled=1;std::strcpy(old.url,assistnow_url);std::strcpy(old.auth.reference,"existing-gps-record");
    tm day{};day.tm_year=126;day.tm_mon=11;day.tm_mday=20;
    uint32_t quota=0;CHECK(reserve_daily(0,day,quota));
    Preferences nvs;CHECK(nvs.begin("gps-aga"));CHECK(nvs.putBytes("provider",&old,sizeof(old))==sizeof(old));CHECK(nvs.putUInt("quota",quota)==4);nvs.end();
    CHECK(nvs.begin("unrelated"));CHECK(nvs.putUInt("sentinel",1234)==4);nvs.end();
    {InternalFlashLease gate;CHECK(gate&&load(s)==Result::Busy);}
    sim_ffat_available=false;CHECK(load(s)==Result::Unavailable&&sim_ffat_files.empty());sim_ffat_available=true;
    sim_ffat_fail_write=true;CHECK(load(s)==Result::WriteFailed&&!sim_ffat_files.count(a));
    sim_ffat_fail_publish=true;CHECK(load(s)==Result::WriteFailed&&!sim_ffat_files.count(a));
    CHECK(load(s)==Result::Ok&&s.sequence==1&&s.quota==quota&&!std::memcmp(&s.config,&old,sizeof(old)));
    CHECK(sim_ffat_files.count(a)&&sim_ffat_files.count(b));
    Config edited=old;edited.automatic=1;
    sim_preferences_fail_gps_aga_settings=true;
    CHECK(save(edited,s)==Result::Ok&&s.sequence==2&&s.config.automatic&&s.quota==quota);
    CHECK(save(edited,s)==Result::Ok&&s.sequence==2);
    sim_ffat_mounted=false;CHECK(load(s)==Result::Ok&&s.sequence==2&&s.config.automatic&&s.quota==quota);
    sim_ffat_fail_write=true;CHECK(reserve(edited,day,s)==Result::WriteFailed);
    CHECK(load(s)==Result::Ok&&s.quota==quota&&s.sequence==2);
    sim_ffat_fail_publish=true;CHECK(reserve(edited,day,s)==Result::WriteFailed);
    CHECK(load(s)==Result::Ok&&s.sequence==3&&s.quota==quota+1);
    CHECK(reserve(edited,day,s)==Result::QuotaDenied);
    auto yesterday=day;--yesterday.tm_mday;CHECK(reserve(edited,yesterday,s)==Result::QuotaDenied);
    Config altered=edited;std::strcpy(altered.auth.reference,"another-gps-record");
    CHECK(reserve(altered,day,s)==Result::Damaged);
    sim_ffat_fail_write=true;CHECK(save(altered,s)==Result::WriteFailed);
    CHECK(load(s)==Result::Ok&&s.sequence==3&&!std::strcmp(s.config.auth.reference,old.auth.reference));
    sim_ffat_fail_publish=true;CHECK(save(altered,s)==Result::WriteFailed);
    CHECK(load(s)==Result::Ok&&s.sequence==4&&s.quota==quota+1&&!std::strcmp(s.config.auth.reference,altered.auth.reference));
    auto tomorrow=day;++tomorrow.tm_mday;uint32_t next=0;CHECK(reserve_daily(quota+1,tomorrow,next));
    CHECK(reserve(altered,tomorrow,s)==Result::Ok&&s.quota==next&&s.sequence==5);
    CHECK(load(s)==Result::Ok&&s.quota==next);
    // Neither corruption nor loss can silently restore the legacy quota.
    (*sim_ffat_files[a])[0]^=1;CHECK(load(s)==Result::Damaged);
    CHECK(FFat.remove(a)&&FFat.remove(b));CHECK(load(s)==Result::Damaged);
    CHECK(nvs.begin("gps-aga",true));Config legacy;CHECK(nvs.getBytes("provider",&legacy,sizeof(legacy))==sizeof(legacy)&&!std::memcmp(&legacy,&old,sizeof(old)));CHECK(nvs.getUInt("quota")==quota);nvs.end();
    CHECK(nvs.begin("unrelated",true));CHECK(nvs.getUInt("sentinel")==1234);nvs.end();
    return 0;
}
