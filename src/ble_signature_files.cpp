#include "ble_signature_files.h"
#include "../sdk/manager/json_reader.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdio>
namespace {
using twatch::addons::json::Reader;
constexpr const char* modes[]={"exact","prefix","contains"};
constexpr const char* temp="/BLE/signatures.tmp";
constexpr const char* backup="/BLE/signatures.bak";
bool read_rule(Reader& rd,BleSignature& r){
    const char* const keys[]={"label","name","name_match","min_rssi","ad_type","pattern","enabled"};
    return rd.object(keys,127,[&](unsigned i){
        std::string s;uint32_t n;int32_t value;
        switch(i){
          case 0:case 1:
            if(!rd.str(s,24)||s.find('\0')!=std::string::npos)return false;
            memcpy(i==0?r.label:r.name,s.c_str(),s.size()+1);return true;
          case 2:
            if(!rd.str(s,8))return false;
            for(unsigned j=0;j<3;++j)if(s==modes[j]){r.name_match=BleNameMatch(j);return true;}return false;
          case 3:
            if(!rd.integer(value)||value<-120||value>0)return false;r.min_rssi=int8_t(value);return true;
          case 4:if(!rd.number(n,0,255))return false;r.ad_type=uint8_t(n);return true;
          case 5:return rd.str(s,48)&&ble_signature_parse_pattern(s.c_str(),r);
          case 6:if(!rd.number(n,0,1))return false;r.enabled=n!=0;return true;
        }return false;
    })&&ble_signature_valid(r);
}
void quote(std::string& out,const char* s){
    out+='"';for(;*s;++s){if(*s=='"'||*s=='\\')out+='\\';out+=*s;}out+='"';
}
bool remove_if(const char* path){return !SD.exists(path)||SD.remove(path);}
}
bool ble_signatures_decode_json(const char* data,size_t len,BleSignature* out,unsigned& count){
    if(!data||!out||!len||len>BLE_SIGNATURE_JSON_MAX)return false;
    Reader rd(data,len);BleSignature rules[BLE_SIGNATURE_MAX]{};unsigned n=0;
    const char* const keys[]={"version","signatures"};
    if(!rd.object(keys,3,[&](unsigned i){
        if(i==0){uint32_t version;return rd.number(version,1,1);}
        return rd.array(0,BLE_SIGNATURE_MAX,[&](){return read_rule(rd,rules[n++]);});
    })||!rd.done())return false;
    memcpy(out,rules,n*sizeof(BleSignature));count=n;return true;
}
bool ble_signatures_encode_json(const BleSignature* items,unsigned count,std::string& out){
    if(count>BLE_SIGNATURE_MAX||(count&&!items))return false;
    std::string json="{\"version\": 1,\n \"signatures\": [";
    for(unsigned i=0;i<count;++i){
        const auto& r=items[i];if(!ble_signature_valid(r))return false;
        if(i)json+=",";json+="\n  {\"label\": ";quote(json,r.label);
        json+=", \"name\": ";quote(json,r.name);json+=", \"name_match\": ";quote(json,modes[unsigned(r.name_match)]);
        char buf[80];snprintf(buf,sizeof(buf),", \"min_rssi\": %d, \"ad_type\": %u, \"pattern\": ",int(r.min_rssi),unsigned(r.ad_type));json+=buf;
        char pattern[49];ble_signature_format_pattern(r,pattern,sizeof(pattern));quote(json,pattern);
        json+=r.enabled?", \"enabled\": 1}":", \"enabled\": 0}";
    }
    json+="\n ]\n}\n";if(json.size()>BLE_SIGNATURE_JSON_MAX)return false;out.swap(json);return true;
}
BleSignatureFileResult ble_signatures_import_sd(){
    if(ble_signatures_monitoring())return BleSignatureFileResult::Busy;
    StorageAccess access;if(!access)return BleSignatureFileResult::Busy;
    auto file=SD.open(BLE_SIGNATURE_FILE,FILE_READ);if(!file)return BleSignatureFileResult::Missing;
    size_t n=file.size();if(!n||n>BLE_SIGNATURE_JSON_MAX)return BleSignatureFileResult::Invalid;
    std::string data(n,'\0');bool ok=file.read(reinterpret_cast<uint8_t*>(&data[0]),n)==n;file.close();
    BleSignature rules[BLE_SIGNATURE_MAX]{};unsigned count=0;
    if(!ok||!ble_signatures_decode_json(data.data(),data.size(),rules,count))return BleSignatureFileResult::Invalid;
    return ble_signatures_replace(rules,count)?BleSignatureFileResult::Ok:BleSignatureFileResult::SaveFailed;
}
BleSignatureFileResult ble_signatures_export_sd(){
    StorageAccess access;if(!access)return BleSignatureFileResult::Busy;
    BleSignature items[BLE_SIGNATURE_MAX]{};unsigned count=ble_signatures_count();
    for(unsigned i=0;i<count;++i)items[i]=*ble_signatures_get(i);
    std::string data;if(!ble_signatures_encode_json(items,count,data))return BleSignatureFileResult::Invalid;
    if(!SD.exists("/BLE")&&!SD.mkdir("/BLE"))return BleSignatureFileResult::SaveFailed;
    auto file=SD.open(temp,FILE_WRITE);if(!file)return BleSignatureFileResult::SaveFailed;
    bool ok=file.write(reinterpret_cast<const uint8_t*>(data.data()),data.size())==data.size();file.close();
    if(!ok)return BleSignatureFileResult::SaveFailed;
    if(SD.exists(BLE_SIGNATURE_FILE)&&(!remove_if(backup)||!SD.rename(BLE_SIGNATURE_FILE,backup)))return BleSignatureFileResult::SaveFailed;
    if(!SD.rename(temp,BLE_SIGNATURE_FILE)){
        if(SD.exists(backup)&&!SD.exists(BLE_SIGNATURE_FILE))SD.rename(backup,BLE_SIGNATURE_FILE);
        return BleSignatureFileResult::SaveFailed;
    }
    remove_if(backup);return BleSignatureFileResult::Ok;
}
