#include "../../src/ble_signatures.h"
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
    ble_signatures_load();CHECK(ble_signatures_put(0,r));CHECK(ble_signatures_select_all(false));CHECK(!ble_signatures_start());
    CHECK(ble_signatures_select_all(true));CHECK(ble_signatures_start());
    ble_signatures_observe(adv,sizeof(adv),-60,100);CHECK(ble_signatures_alert_count()==1);
    ble_signatures_observe(adv,sizeof(adv),-60,200);CHECK(ble_signatures_alert_count()==1);
    ble_signatures_observe(adv,sizeof(adv),-60,30200);CHECK(ble_signatures_alert_count()==2);
    CHECK(!ble_signatures_remove(0));ble_signatures_stop();CHECK(ble_signatures_remove(0));CHECK(ble_signatures_count()==0);
    ble_signatures_clear_alerts();CHECK(ble_signatures_alert_count()==0);return 0;
}
