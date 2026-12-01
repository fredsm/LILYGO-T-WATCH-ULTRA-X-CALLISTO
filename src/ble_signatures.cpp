#include "ble_signatures.h"
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cctype>

namespace {
BleSignature rules[BLE_SIGNATURE_MAX]{};
unsigned count=0;
bool loaded=false,monitoring=false;
uint32_t last[BLE_SIGNATURE_MAX]{};
bool seen[BLE_SIGNATURE_MAX]{};
BleSignatureAlert history[BLE_ALERT_MAX]{};
unsigned alerts=0,head=0;
uint32_t revision=0;
constexpr uint32_t cooldown=30000;
int nibble(char c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='A'&&c<='F')return c-'A'+10;
    if(c>='a'&&c<='f')return c-'a'+10;
    return -1;
}
bool text_ok(const char* s,size_t n){
    size_t i=0;for(;i<n&&s[i];++i)if(s[i]<' '||s[i]>'~'||s[i]=='|')return false;
    return i<n;
}
bool name_matches(const BleSignature& rule,const uint8_t* p,size_t n){
    const size_t len=strlen(rule.name);
    if(!len)return true;
    if(n<len)return false;
    if(rule.name_match==BleNameMatch::Exact)return n==len&&!memcmp(p,rule.name,len);
    if(rule.name_match==BleNameMatch::Prefix)return !memcmp(p,rule.name,len);
    for(size_t i=0;i+len<=n;++i)if(!memcmp(p+i,rule.name,len))return true;
    return false;
}
bool field_matches(const BleSignature& r,const uint8_t* p,size_t n){
    if(n<r.pattern_len)return false;
    for(unsigned i=0;i<r.pattern_len;++i)if((p[i]&r.mask[i])!=(r.pattern[i]&r.mask[i]))return false;
    return true;
}
// Single bounded NVS record; changes publish only after successful write.
// Human-editable SD import/export is deliberately a later adapter.
bool persist(const BleSignature* items,unsigned n){
    char buf[3072]{};
    size_t used=0;
    for(unsigned i=0;i<n;++i){
        const auto& r=items[i];char pattern[49];ble_signature_format_pattern(r,pattern,sizeof(pattern));
        int wrote=snprintf(buf+used,sizeof(buf)-used,"%s|%s|%u|%d|%u|%s|%u\n",r.label,r.name,(unsigned)r.name_match,(int)r.min_rssi,(unsigned)r.ad_type,pattern,r.enabled?1u:0u);
        if(wrote<0||size_t(wrote)>=sizeof(buf)-used)return false;
        used+=size_t(wrote);
    }
    Preferences p;if(!p.begin("ble-signatures",false))return false;
    bool ok=used?p.putString("rules",buf)==used:(p.remove("rules"),!p.isKey("rules"));
    p.end();return ok;
}
}
bool ble_signature_valid(const BleSignature& r){
    if(!text_ok(r.label,sizeof(r.label))||!r.label[0]||!text_ok(r.name,sizeof(r.name)))return false;
    if(unsigned(r.name_match)>2||r.min_rssi<-120||r.min_rssi>0||r.pattern_len>16)return false;
    if(bool(r.ad_type)!=bool(r.pattern_len))return false;
    bool constrained=false;
    for(unsigned i=0;i<r.pattern_len;++i){if(r.mask[i]!=0&&r.mask[i]!=255)return false;if(r.mask[i])constrained=true;}
    return (r.name[0]||constrained)&&(!r.ad_type||constrained);
}
bool ble_signature_parse_pattern(const char* text,BleSignature& r){
    uint8_t bytes[16]{},masks[16]{};unsigned n=0;
    const char* p=text?text:"";
    while(*p){
        while(*p==' ')++p;if(!*p)break;
        if(n==16||!p[1])return false;
        if(p[0]=='?'&&p[1]=='?')masks[n]=0;
        else{int a=nibble(p[0]),b=nibble(p[1]);if(a<0||b<0)return false;bytes[n]=uint8_t(a*16+b);masks[n]=255;}
        ++n;p+=2;
    }
    r.pattern_len=n;memcpy(r.pattern,bytes,sizeof(bytes));memcpy(r.mask,masks,sizeof(masks));return true;
}
void ble_signature_format_pattern(const BleSignature& r,char* out,size_t cap){
    if(!out||!cap)return;out[0]=0;
    for(unsigned i=0;i<r.pattern_len&&i<16&&3*i+3<cap;++i){
        if(r.mask[i])snprintf(out+3*i,cap-3*i,"%02X ",r.pattern[i]);
        else snprintf(out+3*i,cap-3*i,"?? ");
    }
    size_t n=strlen(out);if(n&&out[n-1]==' ')out[n-1]=0;
}
bool ble_signature_matches(const BleSignature& r,const uint8_t* p,size_t n,int rssi){
    if(!ble_signature_valid(r)||!p||n>62||rssi<r.min_rssi)return false;
    bool name=!r.name[0],field=!r.ad_type;
    for(size_t i=0;i<n;){
        unsigned len=p[i++];if(!len){while(i<n)if(p[i++]!=0)return false;break;}
        if(len>n-i)return false; // malformed TLV: do not match
        uint8_t type=p[i];const uint8_t* value=p+i+1;size_t bytes=len-1;
        if((type==8||type==9)&&name_matches(r,value,bytes))name=true;
        if(type==r.ad_type&&field_matches(r,value,bytes))field=true;
        i+=len;
    }
    return name&&field;
}
void ble_signatures_load(){
    if(loaded)return;loaded=true;
    Preferences p;if(!p.begin("ble-signatures",true))return;
    auto raw=p.getString("rules","");p.end();
    if(raw.length()>3071)return;
    char buf[3072];raw.toCharArray(buf,sizeof(buf));
    char* pos=buf;
    while(*pos&&count<BLE_SIGNATURE_MAX){
        char* end=strchr(pos,'\n');if(!end)break;*end=0;
        char* fields[7]={pos};unsigned n=1;
        for(char* q=pos;*q;++q)if(*q=='|'&&n<7){*q=0;fields[n++]=q+1;}
        if(n==7){
            BleSignature r{};
            if(strlen(fields[0])<sizeof(r.label)&&strlen(fields[1])<sizeof(r.name)){
                strcpy(r.label,fields[0]);strcpy(r.name,fields[1]);
                r.name_match=BleNameMatch(atoi(fields[2]));r.min_rssi=int8_t(atoi(fields[3]));r.ad_type=uint8_t(atoi(fields[4]));r.enabled=!strcmp(fields[6],"1");
                if(ble_signature_parse_pattern(fields[5],r)&&ble_signature_valid(r))rules[count++]=r;
            }
        }
        pos=end+1;
    }
}
unsigned ble_signatures_count(){ble_signatures_load();return count;}
const BleSignature* ble_signatures_get(unsigned i){ble_signatures_load();return i<count?rules+i:nullptr;}
bool ble_signatures_put(unsigned i,const BleSignature& value){
    ble_signatures_load();if(i>count||i>=BLE_SIGNATURE_MAX||!ble_signature_valid(value)||monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));copy[i]=value;
    unsigned n=i==count?count+1:count;
    if(!persist(copy,n))return false;memcpy(rules,copy,sizeof(copy));count=n;return true;
}
bool ble_signatures_remove(unsigned i){
    ble_signatures_load();if(i>=count||monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));
    for(unsigned j=i;j+1<count;++j)copy[j]=copy[j+1];
    if(!persist(copy,count-1))return false;
    memcpy(rules,copy,sizeof(copy));--count;return true;
}
bool ble_signatures_select_all(bool enable){
    ble_signatures_load();if(monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));
    for(unsigned i=0;i<count;++i)copy[i].enabled=enable;
    if(!persist(copy,count))return false;memcpy(rules,copy,sizeof(copy));return true;
}
bool ble_signatures_monitoring(){return monitoring;}
bool ble_signatures_start(){
    ble_signatures_load();if(monitoring)return true;
    bool any=false;for(unsigned i=0;i<count;++i)any|=rules[i].enabled;
    if(!any)return false;
    memset(seen,0,sizeof(seen));monitoring=true;return true;
}
void ble_signatures_stop(){monitoring=false;}
void ble_signatures_observe(const uint8_t* adv,size_t len,int rssi,uint32_t now){
    if(!monitoring)return;
    for(unsigned i=0;i<count;++i){
        const auto& r=rules[i];if(!r.enabled||(seen[i]&&uint32_t(now-last[i])<cooldown))continue;
        if(!ble_signature_matches(r,adv,len,rssi))continue;
        seen[i]=true;last[i]=now;
        head=(head+1)%BLE_ALERT_MAX;auto& a=history[head];
        snprintf(a.label,sizeof(a.label),"%s",r.label);a.rssi=int8_t(rssi);a.seen_ms=now;
        if(alerts<BLE_ALERT_MAX)++alerts;++revision;
    }
}
unsigned ble_signatures_alert_count(){return alerts;}
const BleSignatureAlert* ble_signatures_alert(unsigned i){return i<alerts?&history[(head+BLE_ALERT_MAX-i)%BLE_ALERT_MAX]:nullptr;}
uint32_t ble_signatures_alert_revision(){return revision;}
void ble_signatures_clear_alerts(){alerts=0;++revision;}
