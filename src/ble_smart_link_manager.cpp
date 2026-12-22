#include "ble_smart_link_manager.h"
#include "ble_smart_link_gatt.h"
#include <cstring>
#ifdef TWATCH_SIMULATOR
#include <Preferences.h>
#else
#include <nvs.h>
#endif

namespace {
constexpr char ns[]="smart-link",key[]="trust-v1";
constexpr uint8_t version=1;
constexpr size_t record_size=34; // version, present flag, SHA-256
enum class Read:uint8_t { Missing, Ok, Error };
// A failed explicit revocation must not admit a new trusted session in this
// boot. Do not claim durable success if flash failed; user may retry Forget.
bool storage_blocked=false;
#ifdef TWATCH_SIMULATOR
bool fail_read=false,fail_write=false;
Read read_record(uint8_t (&out)[record_size]){
    if(fail_read)return Read::Error;
    Preferences prefs;if(!prefs.begin(ns,true))return Read::Error;
    const bool exists=prefs.isKey(key);
    const size_t n=prefs.getBytesLength(key);
    const bool ok=n==sizeof(out)&&prefs.getBytes(key,out,sizeof(out))==sizeof(out);
    prefs.end();return !exists?Read::Missing:ok?Read::Ok:Read::Error;
}
bool write_record(const uint8_t (&record)[record_size]){
    if(fail_write)return false;
    Preferences prefs;if(!prefs.begin(ns,false))return false;
    const bool ok=prefs.putBytes(key,record,sizeof(record))==sizeof(record);
    prefs.end();return ok;
}
#else
Read read_record(uint8_t (&out)[record_size]){
    nvs_handle_t h{};
    auto rc=nvs_open(ns,NVS_READONLY,&h);
    if(rc==ESP_ERR_NVS_NOT_FOUND)return Read::Missing;
    if(rc!=ESP_OK)return Read::Error;
    size_t n=sizeof(out);rc=nvs_get_blob(h,key,out,&n);nvs_close(h);
    if(rc==ESP_ERR_NVS_NOT_FOUND)return Read::Missing;
    return rc==ESP_OK&&n==sizeof(out)?Read::Ok:Read::Error;
}
bool write_record(const uint8_t (&record)[record_size]){
    nvs_handle_t h{};
    if(nvs_open(ns,NVS_READWRITE,&h)!=ESP_OK)return false;
    auto rc=nvs_set_blob(h,key,record,sizeof(record));
    if(rc==ESP_OK)rc=nvs_commit(h);
    nvs_close(h);return rc==ESP_OK;
}
#endif
bool nonzero(const uint8_t* data,size_t n){
    uint8_t bits=0;for(size_t i=0;i<n;++i)bits|=data[i];return bits!=0;
}
SmartLinkTrust load(SmartLinkBond* out=nullptr){
    if(storage_blocked)return SmartLinkTrust::Unavailable;
    uint8_t record[record_size]{};
    const auto result=read_record(record);
    if(result==Read::Missing)return SmartLinkTrust::Empty;
    if(result!=Read::Ok||record[0]!=version||record[1]>1||
       bool(record[1])!=nonzero(record+2,32))return SmartLinkTrust::Unavailable;
    if(!record[1])return SmartLinkTrust::Empty;
    if(out)memcpy(out->digest,record+2,sizeof(out->digest));
    return SmartLinkTrust::Trusted;
}
}

SmartLinkTrust smart_link_manager_trust(){return load();}
bool smart_link_manager_enroll(){
    return !smart_gatt_active()&&load()==SmartLinkTrust::Empty&&
        smart_gatt_start_managed(SmartGattPurpose::Enroll);
}
bool smart_link_manager_connect(){
    return !smart_gatt_active()&&load()==SmartLinkTrust::Trusted&&
        smart_gatt_start_managed(SmartGattPurpose::TrustedTest);
}
bool smart_link_trust_matches(const SmartLinkBond& bond){
    SmartLinkBond stored{};
    if(load(&stored)!=SmartLinkTrust::Trusted)return false;
    uint8_t difference=0;
    for(size_t i=0;i<sizeof(bond.digest);++i)difference|=stored.digest[i]^bond.digest[i];
    return difference==0;
}
bool smart_link_trust_save_verified(const SmartLinkBond& bond){
    if(load()!=SmartLinkTrust::Empty||!nonzero(bond.digest,sizeof(bond.digest)))return false;
    uint8_t record[record_size]={version,1};
    memcpy(record+2,bond.digest,sizeof(bond.digest));
    if(write_record(record))return true;
    storage_blocked=true;return false;
}
bool smart_link_manager_forget(){
    // Stop authorization first, including when native teardown needs retry.
    // This removes only our app trust, not keys shared with other BLE tools.
    if(smart_gatt_active())smart_gatt_stop();
    const uint8_t tombstone[record_size]={version,0};
    storage_blocked=!write_record(tombstone);
    return !storage_blocked;
}
#ifdef TWATCH_SIMULATOR
void smart_link_manager_sim_fail_storage(bool read,bool write){fail_read=read;fail_write=write;}
void smart_link_manager_sim_corrupt(){
    Preferences prefs;if(prefs.begin(ns,false)){
        const uint8_t malformed[]={99,1};prefs.putBytes(key,malformed,sizeof(malformed));prefs.end();
    }
    storage_blocked=false;
}
#endif
