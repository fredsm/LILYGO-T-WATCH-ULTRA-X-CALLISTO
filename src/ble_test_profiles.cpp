#include "ble_test_profiles.h"
#include <Preferences.h>
#include <cstdio>
#include <cstring>
bool ble_test_profile_valid(const BleTestProfile& p){
    unsigned i=0;
    for(;i<sizeof(p.suffix)&&p.suffix[i];++i){
        char c=p.suffix[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    }
    return i<sizeof(p.suffix)&&(p.duration_s==5||p.duration_s==10||p.duration_s==30)&&
        (p.interval_ms==500||p.interval_ms==1000||p.interval_ms==2000);
}
bool ble_test_profile_get(unsigned i,BleTestProfile& out){
    if(i>=BLE_TEST_PROFILE_COUNT)return false;
    BleTestProfile p{};
    if(i)snprintf(p.suffix,sizeof(p.suffix),"%u",i+1);
    char key[8];snprintf(key,sizeof(key),"slot%u",i);
    Preferences prefs;
    if(prefs.begin("ble-test",true)){
        auto raw=prefs.getString(key,"");prefs.end();
        unsigned duration=0,interval=0;char suffix[13]{},extra=0;
        // A sentinel ':' permits empty suffixes without special-case parsing.
        if(sscanf(raw.c_str(),"%u|%u|:%12s%c",&duration,&interval,suffix,&extra)>=2&&duration<=255&&interval<=65535){
            BleTestProfile candidate{};candidate.duration_s=duration;candidate.interval_ms=interval;
            strcpy(candidate.suffix,suffix);
            char encoded[40];snprintf(encoded,sizeof(encoded),"%u|%u|:%s",duration,interval,suffix);
            if(!strcmp(raw.c_str(),encoded)&&ble_test_profile_valid(candidate))p=candidate;
        }
    }
    out=p;return true;
}
bool ble_test_profile_put(unsigned i,const BleTestProfile& p){
    if(i>=BLE_TEST_PROFILE_COUNT||!ble_test_profile_valid(p))return false;
    char key[8],buf[40];snprintf(key,sizeof(key),"slot%u",i);
    snprintf(buf,sizeof(buf),"%u|%u|:%s",unsigned(p.duration_s),unsigned(p.interval_ms),p.suffix);
    Preferences prefs;if(!prefs.begin("ble-test",false))return false;
    bool ok=prefs.putString(key,buf)==strlen(buf);prefs.end();return ok;
}
void ble_test_profile_name(const BleTestProfile& p,char* out,size_t cap){
    if(!out||!cap)return;
    if(!ble_test_profile_valid(p)){out[0]=0;return;}
    snprintf(out,cap,"TW-TEST%s%s",p.suffix[0]?"-":"",p.suffix);
}
size_t ble_test_profile_payload(const BleTestProfile& p,uint8_t* out,size_t cap){
    if(!ble_test_profile_valid(p)||!out)return 0;
    char name[21];ble_test_profile_name(p,name,sizeof(name));size_t n=strlen(name);
    if(cap<n+5)return 0;
    out[0]=2;out[1]=1;out[2]=6;out[3]=uint8_t(n+1);out[4]=9;memcpy(out+5,name,n);return n+5;
}
