#include "../../src/flash_preferences.h"
#include "../../src/nvs_usage.h"
#include "../../src/internal_flash_gate.h"
#include <FFat.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#include <vector>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    sim::hardware.sd_ready=false;Preferences old;CHECK(old.begin("map-catalog",false));
    std::vector<uint8_t> source(3686,42),large(29286,17),got(large.size());
    CHECK(old.putBytes("settings",source.data(),source.size())==source.size());
    CHECK(old.putUInt("unrelated",123)==4);
    FlashPreferences files;
    sim_ffat_available=false;CHECK(!files.begin("map-catalog",true));sim_ffat_available=true;
    CHECK(files.begin("map-catalog",false));sim_ffat_fail_write=true;
    CHECK(!files.getBytesLength("settings")&&old.isKey("settings"));
    CHECK(files.begin("map-catalog",false)&&files.getBytesLength("settings")==source.size());
    CHECK(files.getBytes("settings",got.data(),got.size())==source.size()&&!memcmp(got.data(),source.data(),source.size()));
    CHECK(old.isKey("settings"));
    // Valid large records do not depend on NVS capacity or SD availability.
    sim_preferences_fail_map_settings=true;
    CHECK(files.putBytes("settings",large.data(),large.size())==large.size());
    CHECK(files.getBytes("settings",got.data(),got.size())==large.size()&&got==large&&old.isKey("settings"));
    flash_preferences_sim_reboot();CHECK(files.getBytes("settings",got.data(),got.size())==large.size()&&!old.isKey("settings")&&old.getUInt("unrelated")==123);
    sim_ffat_fail_write=true;CHECK(!files.putBytes("settings",source.data(),source.size()));
    CHECK(files.begin("map-catalog",false)&&files.getBytes("settings",got.data(),got.size())==large.size()&&got==large);
    sim_ffat_fail_publish=true;CHECK(!files.putBytes("settings",source.data(),source.size()));
    CHECK(files.begin("map-catalog",false)&&files.getBytes("settings",got.data(),got.size())==source.size()&&!memcmp(got.data(),source.data(),source.size()));
    {InternalFlashLease gate;CHECK(gate&&!files.begin("map-catalog",true));}
    CHECK(files.begin("map-catalog",false)&&files.remove("settings")&&!files.isKey("settings"));
    CHECK(files.begin("map-catalog",true)&&!files.isKey("settings"));
    // A corrupt record must never be mistaken for an empty slot or overwritten.
    CHECK(files.begin("map-catalog",false)&&files.putBytes("profile0",source.data(),source.size())==source.size());
    auto bad=sim_ffat_files.find("/Settings/kv-map-catalog-profile0.a");CHECK(bad!=sim_ffat_files.end());(*bad->second)[sizeof(uint32_t)*8]^=1;
    CHECK(files.getBytes("profile0",got.data(),got.size())==0&&!files.good());
    CHECK(files.begin("map-catalog",false)&&!files.putBytes("profile0",large.data(),large.size()));
    CHECK(FFat.remove("/Settings/kv-map-catalog-profile0.a"));
    CHECK(files.begin("map-catalog",false)&&files.isKey("profile0")&&!files.good()&&!files.putBytes("profile0",source.data(),source.size()));
    // A legacy key changed by an older firmware after migration is retained.
    CHECK(old.putBytes("profile1",source.data(),source.size())==source.size());
    CHECK(files.begin("map-catalog",false)&&files.getBytes("profile1",got.data(),got.size())==source.size());
    CHECK(old.putBytes("profile1",large.data(),large.size())==large.size());flash_preferences_sim_reboot();
    CHECK(files.getBytes("profile1",got.data(),got.size())==source.size()&&old.getBytesLength("profile1")==large.size());
    // Text migration preserves original bytes; later deletion publishes a tombstone.
    old.end();CHECK(old.begin("nfc_profiles",false)&&old.putString("profiles","v1\nfoo")>0);
    CHECK(files.begin("nfc_profiles",false)&&!strcmp(files.getString("profiles","").c_str(),"v1\nfoo")&&old.isKey("profiles"));
    CHECK(files.remove("profiles")&&!old.isKey("profiles")&&!files.isKey("profiles"));
    CHECK(files.begin("map-catalog",false)&&!files.putBytes("unrelated",source.data(),source.size())); // never arbitrary NVS keys
    nvs_usage::Report report;CHECK(nvs_usage::snapshot(report)&&report.count>0);
    bool found=false;for(unsigned i=0;i<report.count;++i)if(!strcmp(report.rows[i].name,"map-catalog"))found=true;CHECK(found);
    return 0;
}
