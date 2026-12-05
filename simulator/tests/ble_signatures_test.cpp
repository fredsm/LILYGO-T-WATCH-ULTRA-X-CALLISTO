#include "../../src/ble_signatures.h"
#include "../../src/memory_manager.h"
#include "../../src/ble_signature_files.h"
#include "../../src/ble_test_profiles.h"
#include "../../src/storage_manager.h"
#include <SD.h>
#include <string>
#include <cstring>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"Line %d failed: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    BleSignature r{};strcpy(r.label,"Lab sensor");strcpy(r.name,"TEST");r.min_rssi=-80;
    uint8_t adv[]={5,9,'T','E','S','T',5,0xff,0xAA,0xBB,0x12,0xCC};
    CHECK(ble_signature_valid(r));CHECK(ble_signature_matches(r,adv,sizeof(adv),-60));
    CHECK(!ble_signature_matches(r,adv,sizeof(adv),-90));CHECK(!ble_signature_matches(r,adv,sizeof(adv)-1,-60));
    strcpy(r.name,"TES");CHECK(!ble_signature_matches(r,adv,sizeof(adv),-60));
    r.name_match=BleNameMatch::Prefix;CHECK(ble_signature_matches(r,adv,sizeof(adv),-60));
    strcpy(r.name,"ES");r.name_match=BleNameMatch::Contains;CHECK(ble_signature_matches(r,adv,sizeof(adv),-60));
    r.ad_type=0xff;CHECK(ble_signature_parse_pattern("AA BB ?? CC",r));CHECK(ble_signature_matches(r,adv,sizeof(adv),-60));
    CHECK(!ble_signature_parse_pattern("AA X1",r));CHECK(ble_signature_parse_pattern("AA BB 99 CC",r));CHECK(!ble_signature_matches(r,adv,sizeof(adv),-60));
    CHECK(ble_signature_parse_pattern("AA BB ?? CC",r));CHECK(ble_signature_valid(r));
    sim_heap_mock::fail_psram=true;
    CHECK(!ble_signatures_put(0,r)&&!ble_signatures_start());
    sim_heap_mock::fail_psram=false;
    ble_signatures_load();CHECK(ble_signatures_put(0,r));CHECK(ble_signatures_select_all(false));CHECK(!ble_signatures_start());
    CHECK(ble_signatures_select_all(true));CHECK(ble_signatures_start());
    ble_signatures_observe(adv,sizeof(adv),-60,100);CHECK(ble_signatures_alert_count()==1);
    ble_signatures_observe(adv,sizeof(adv),-60,200);CHECK(ble_signatures_alert_count()==1);
    ble_signatures_observe(adv,sizeof(adv),-60,30200);CHECK(ble_signatures_alert_count()==2);
    CHECK(!ble_signatures_remove(0));ble_signatures_stop();CHECK(ble_signatures_remove(0));CHECK(ble_signatures_count()==0);
    CHECK(ble_signatures_clear_alerts());CHECK(ble_signatures_alert_count()==0);
    // JSON round trip, including escape characters and whole-byte wildcards.
    strcpy(r.label,"Lab \"sensor\\");
    std::string json;
    CHECK(ble_signatures_encode_json(&r,1,json));
    BleSignature parsed[BLE_SIGNATURE_MAX]{};unsigned n=99;
    CHECK(ble_signatures_decode_json(json.data(),json.size(),parsed,n));CHECK(n==1);
    CHECK(!strcmp(parsed[0].label,r.label));CHECK(ble_signature_matches(parsed[0],adv,sizeof(adv),-60));
    CHECK(!ble_signatures_decode_json(json.data(),json.size()-3,parsed,n));CHECK(n==1);
    const char* duplicate="{\"version\":1,\"version\":1,\"signatures\":[]}";
    CHECK(!ble_signatures_decode_json(duplicate,strlen(duplicate),parsed,n));CHECK(n==1);
    std::string invalid=json;invalid.replace(invalid.find("-80"),3,"-121");
    CHECK(!ble_signatures_decode_json(invalid.data(),invalid.size(),parsed,n));
    CHECK(ble_signatures_replace(&r,1));
    storage_init(true);
    CHECK(ble_signatures_export_sd()==BleSignatureFileResult::Ok);
    CHECK(ble_signatures_replace(nullptr,0));
    CHECK(ble_signatures_import_sd()==BleSignatureFileResult::Ok);
    CHECK(ble_signatures_count()==1&&!strcmp(ble_signatures_get(0)->label,r.label));
    auto bad=SD.open(BLE_SIGNATURE_FILE,FILE_WRITE);bad.print("{bad");bad.close();
    CHECK(ble_signatures_import_sd()==BleSignatureFileResult::Invalid);CHECK(ble_signatures_count()==1);
    CHECK(storage_try_usb_claim());
    CHECK(ble_signatures_import_sd()==BleSignatureFileResult::Busy);
    CHECK(ble_signatures_export_sd()==BleSignatureFileResult::Busy);storage_usb_release();storage_media_inserted();
    CHECK(!ble_signatures_keep_history());CHECK(ble_signatures_set_keep_history(true));
    CHECK(ble_signatures_set_vibrate(false));CHECK(ble_signatures_start());
    CHECK(ble_signatures_import_sd()==BleSignatureFileResult::Busy);
    ble_signatures_observe(adv,sizeof(adv),-60,40000);
    ble_signatures_service(40000);
    ble_signatures_sim_reboot();
    CHECK(ble_signatures_keep_history()&&!ble_signatures_vibrate()&&!ble_signatures_monitoring());
    CHECK(ble_signatures_alert_count()==1&&ble_signatures_alert(0)->restored);
    CHECK(!strcmp(ble_signatures_alert(0)->label,r.label));
    CHECK(ble_signatures_clear_alerts());ble_signatures_sim_reboot();CHECK(ble_signatures_alert_count()==0);
    CHECK(ble_signatures_start());ble_signatures_observe(adv,sizeof(adv),-60,50000);ble_signatures_stop();
    ble_signatures_sim_reboot();CHECK(ble_signatures_alert_count()==1);
    CHECK(ble_signatures_set_keep_history(false));ble_signatures_sim_reboot();CHECK(!ble_signatures_keep_history()&&ble_signatures_alert_count()==0);
    BleTestProfile profile{};CHECK(ble_test_profile_get(0,profile));CHECK(profile.duration_s==30&&profile.interval_ms==500);
    strcpy(profile.suffix,"Lab_1");profile.duration_s=5;profile.interval_ms=2000;
    CHECK(ble_test_profile_put(3,profile));BleTestProfile restored{};CHECK(ble_test_profile_get(3,restored));
    CHECK(!strcmp(restored.suffix,"Lab_1")&&restored.duration_s==5&&restored.interval_ms==2000);
    uint8_t bytes[31];size_t size=ble_test_profile_payload(restored,bytes,sizeof(bytes));CHECK(size==18);
    CHECK(bytes[3]==14&&bytes[4]==9&&!memcmp(bytes+5,"TW-TEST-Lab_1",13));
    CHECK(!ble_test_profile_payload(restored,bytes,4));
    restored.interval_ms=10;CHECK(!ble_test_profile_put(3,restored));
    restored.interval_ms=500;strcpy(restored.suffix,"bad name");CHECK(!ble_test_profile_put(3,restored));
    CHECK(ble_test_profile_get(3,restored)&&restored.interval_ms==2000);
    // Built-ins are independent of the sixteen custom rule slots.
    CHECK(ble_signatures_replace(nullptr,0));
    CHECK(ble_signatures_builtin_selection()==0);
    const uint8_t hid[]={5,3,0x0f,0x18,0x12,0x18};
    const uint8_t serial[]={5,3,0x0f,0x18,0xe0,0xff};
    const uint8_t serial_name[]={6,9,'H','C','-','0','5'};
    const uint8_t meta[]={3,0xff,0x53,0x0d};
    const uint8_t blocked[]={3,0xff,0x53,0x0d,3,3,0x4c,0x00};
    const uint8_t drone[]={5,0x16,0xfa,0xff,0x0d,0x02};
    uint8_t findmy[31]={30,0xff,0x4c,0x00,0x12,0x19};
    CHECK(ble_builtin_matches(hid,sizeof(hid))==ble_builtin_bit(BleBuiltin::Hid));
    CHECK(ble_builtin_matches(serial,sizeof(serial))==ble_builtin_bit(BleBuiltin::Serial));
    CHECK(ble_builtin_matches(serial_name,sizeof(serial_name))==ble_builtin_bit(BleBuiltin::Serial));
    CHECK(ble_builtin_matches(meta,sizeof(meta))==ble_builtin_bit(BleBuiltin::Meta));
    CHECK(ble_builtin_matches(blocked,sizeof(blocked))==0);
    CHECK(ble_builtin_matches(drone,sizeof(drone))==ble_builtin_bit(BleBuiltin::RemoteId));
    CHECK(ble_builtin_matches(findmy,sizeof(findmy))==ble_builtin_bit(BleBuiltin::FindMy));
    CHECK(ble_builtin_matches(findmy,sizeof(findmy)-1)==0);
    CHECK(ble_builtin_matches(meta,sizeof(meta)-1)==0);
    const uint8_t combined[]={3,3,0x12,0x18,3,0xff,0x53,0x0d};
    CHECK(ble_builtin_matches(combined,sizeof(combined))==(ble_builtin_bit(BleBuiltin::Hid)|ble_builtin_bit(BleBuiltin::Meta)));
    CHECK(ble_signatures_select_builtins(ble_builtin_bit(BleBuiltin::Hid)));
    ble_signatures_sim_reboot();CHECK(ble_signatures_builtin_selection()==ble_builtin_bit(BleBuiltin::Hid));
    CHECK(ble_signatures_start());CHECK(!ble_signatures_select_builtins(BLE_BUILTIN_ALL));
    CHECK(ble_signatures_clear_alerts());
    ble_signatures_observe(meta,sizeof(meta),-60,60000);CHECK(ble_signatures_alert_count()==0);
    ble_signatures_observe(hid,sizeof(hid),-60,60001);CHECK(ble_signatures_alert_count()==1);
    CHECK(!strcmp(ble_signatures_alert(0)->label,"HID devices"));
    ble_signatures_observe(hid,sizeof(hid),-60,60002);CHECK(ble_signatures_alert_count()==1);
    ble_signatures_stop();CHECK(ble_signatures_select_builtins(BLE_BUILTIN_ALL));
    CHECK(ble_signatures_select_builtins(0));CHECK(!ble_signatures_start());
    return 0;
}
