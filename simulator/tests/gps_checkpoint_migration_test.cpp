#include "../../src/gps_history.h"
#include "../../src/gps_external.h"
#include "../../src/flash_preferences.h"
#include <Preferences.h>
#include <FFat.h>
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    sim::hardware.sd_ready=false;Preferences p;CHECK(p.begin("gps-history",false));
    GpsHistoryData legacy;legacy.count=2;legacy.records[0].lat=35;legacy.records[0].lon=-80;legacy.records[0].utc=1797778800;legacy.records[0].satellites=5;
    legacy.records[1]=legacy.records[0];--legacy.records[1].utc;
    CHECK(p.putBytes("state",&legacy,sizeof(legacy))==sizeof(legacy));
    GpsHistoryRecord last;CHECK(gps_history_last(last)&&last.utc==legacy.records[0].utc&&gps_history_data().count==1);
    CHECK(p.getBytesLength("state")==56);CHECK(gps_history_clear()&&!gps_history_last(last)&&p.getBytesLength("state")==56);p.end();
    CHECK(p.begin("gps-external",false));gps_external::Config provider;provider.mode=gps_external::Mode::Hybrid;strcpy(provider.url,"http://192.168.1.2/location");
    CHECK(p.putBytes("provider",&provider,sizeof(provider))==sizeof(provider));sim_ffat_available=false;
    gps_external::config();CHECK(!gps_external::settings_ready());sim_ffat_available=true;
    CHECK(gps_external::config().mode==provider.mode&&gps_external::settings_ready());CHECK(p.isKey("provider"));
    flash_preferences_sim_reboot();FlashPreferences files;CHECK(files.begin("gps-external",true));gps_external::Config restored;CHECK(files.getBytes("provider",&restored,sizeof(restored))==sizeof(restored)&&!memcmp(&restored,&provider,sizeof(provider))&&!p.isKey("provider"));
    return 0;
}
