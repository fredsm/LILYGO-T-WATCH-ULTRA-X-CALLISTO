#include "wifi_audit.h"
#include "flock.h"
#include <cstring>
#include <Preferences.h>
const char* wifi_audit_signature(const WifiDiscoveryNetwork& network){
    return flock_classify(network.bssid,network.ssid);
}
bool wifi_audit_security_conflict(const WifiDiscoveryNetwork& a,const WifiDiscoveryNetwork& b){
    return a.ssid[0] && !std::strcmp(a.ssid,b.ssid) &&
           std::memcmp(a.bssid,b.bssid,6)!=0 && a.auth!=b.auth;
}
namespace {
const char* const groups[]={"Ring","Axon","Flock Safety","DJI","Parrot","Skydio","Meta/Ray-Ban","IP Camera"};
static_assert(sizeof(groups)/sizeof(groups[0])==WIFI_SIGNATURE_GROUP_COUNT,"Signature group inventory");
bool loaded=false;
uint32_t selected=WIFI_SIGNATURE_GROUP_ALL;
}
const char* wifi_audit_group_name(unsigned i){return i<WIFI_SIGNATURE_GROUP_COUNT?groups[i]:nullptr;}
uint32_t wifi_audit_groups(){
    if(!loaded){
        Preferences p;if(p.begin("wifi-audit",true)){selected=p.getUInt("groups",WIFI_SIGNATURE_GROUP_ALL)&WIFI_SIGNATURE_GROUP_ALL;p.end();}
        loaded=true;
    }
    return selected;
}
bool wifi_audit_set_groups(uint32_t mask){
    Preferences p;if(!p.begin("wifi-audit",false))return false;
    mask&=WIFI_SIGNATURE_GROUP_ALL;
    bool ok=p.putUInt("groups",mask)==sizeof(uint32_t);p.end();if(ok){selected=mask;loaded=true;}return ok;
}
bool wifi_audit_signature_selected(const char* label){
    if(!label)return false;
    const auto mask=wifi_audit_groups();
    for(unsigned i=0;i<WIFI_SIGNATURE_GROUP_COUNT;++i)if(!std::strcmp(label,groups[i]))return (mask&(1u<<i))!=0;
    return false;
}
