#include "ble_signatures.h"
#include "memory_manager.h"
#include <new>
#include "tool_policy.h"
#include <Preferences.h>
#include "flash_preferences.h"
#include "status_cache.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cctype>

namespace {
BleSignature* rules=nullptr;
unsigned count=0;
bool loaded=false,monitoring=false;
uint32_t last[BLE_SIGNATURE_MAX+BLE_BUILTIN_COUNT]{};
bool seen[BLE_SIGNATURE_MAX+BLE_BUILTIN_COUNT]{};
uint32_t selected_builtins=0;
BleSignatureAlert* history=nullptr;
unsigned alerts=0,head=0;
uint32_t revision=0;
bool keep_history=false,vibrate=true,dirty=false,save_failed=false;
uint32_t last_flush=0;
constexpr uint32_t cooldown=30000;
struct TextBuffer {
    size_t size;char* data;
    explicit TextBuffer(size_t n):size(n),data(static_cast<char*>(tw_memory::allocate(MemoryOwner::BLEAudit,n))){if(data)data[0]=0;}
    ~TextBuffer(){if(data)tw_memory::release(MemoryOwner::BLEAudit,data,size);}
};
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
// Single bounded internal flash record; changes publish after verified write.
// The SD JSON adapter uses the same transactional replacement path.
bool persist(const BleSignature* items,unsigned n){
    TextBuffer storage(3072);auto* buf=storage.data;if(!buf)return false;
    size_t used=0;
    for(unsigned i=0;i<n;++i){
        const auto& r=items[i];char pattern[49];ble_signature_format_pattern(r,pattern,sizeof(pattern));
        int wrote=snprintf(buf+used,storage.size-used,"%s|%s|%u|%d|%u|%s|%u\n",r.label,r.name,(unsigned)r.name_match,(int)r.min_rssi,(unsigned)r.ad_type,pattern,r.enabled?1u:0u);
        if(wrote<0||size_t(wrote)>=storage.size-used)return false;
        used+=size_t(wrote);
    }
    FlashPreferences p;if(!p.begin("ble-signatures",false))return false;
    bool ok=used?p.putString("rules",buf)==used:p.remove("rules");
    p.end();return ok;
}
bool save_history(){
    if(!keep_history||!dirty)return true;
    TextBuffer storage(1600);auto* buf=storage.data;if(!buf){save_failed=true;return false;}
    size_t used=0;
    // oldest first, so restore preserves the ring ordering
    for(unsigned i=alerts;i>0;--i){
        const auto& a=history[(head+BLE_ALERT_MAX-(i-1))%BLE_ALERT_MAX];
        int n=snprintf(buf+used,storage.size-used,"%s|%d|%lu|%s\n",a.label,int(a.rssi),(unsigned long)a.seen_ms,a.utc);
        if(n<0||size_t(n)>=storage.size-used){save_failed=true;return false;}
        used+=size_t(n);
    }
    FlashPreferences p;
    if(!p.begin("ble-signatures",false)){save_failed=true;return false;}
    bool ok=used?p.putString("history",buf)==used:p.remove("history");
    p.end();save_failed=!ok;if(ok)dirty=false;return ok;
}
void restore_history(const char* raw){
    if(strlen(raw)>=1600)return;
    TextBuffer storage(1600);auto* buf=storage.data;if(!buf){save_failed=true;return;}strcpy(buf,raw);
    char* p=buf;
    while(*p&&alerts<BLE_ALERT_MAX){
        char* end=strchr(p,'\n');if(!end)break;*end=0;
        char* fields[4]={p};unsigned n=1;
        for(char* q=p;*q;++q)if(*q=='|'&&n<4){*q=0;fields[n++]=q+1;}
        if(n==4&&strlen(fields[0])<=24&&fields[0][0]&&text_ok(fields[0],25)){
            char *rssi_end=nullptr,*ms_end=nullptr;
            long rssi=strtol(fields[1],&rssi_end,10);
            unsigned long ms=strtoul(fields[2],&ms_end,10);
            size_t len=strlen(fields[3]);
            bool utc_ok=len==0||len==20;
            if(len==20)for(unsigned j=0;j<20;++j){
                char c=fields[3][j];
                if(j==4||j==7)utc_ok&=c=='-';
                else if(j==10)utc_ok&=c=='T';
                else if(j==13||j==16)utc_ok&=c==':';
                else if(j==19)utc_ok&=c=='Z';
                else utc_ok&=c>='0'&&c<='9';
            }
            if(rssi_end!=fields[1]&&!*rssi_end&&rssi>=-128&&rssi<=127&&ms_end!=fields[2]&&!*ms_end&&ms<=UINT32_MAX&&utc_ok){
                head=(head+1)%BLE_ALERT_MAX;auto& a=history[head];a={};
                strcpy(a.label,fields[0]);a.rssi=int8_t(rssi);a.seen_ms=uint32_t(ms);strcpy(a.utc,fields[3]);a.restored=true;++alerts;
            }
        }
        p=end+1;
    }
}

}
bool ble_signature_valid(const BleSignature& r){
    if(!text_ok(r.label,sizeof(r.label))||!r.label[0]||!text_ok(r.name,sizeof(r.name)))return false;
    if(unsigned(r.name_match)>2||r.min_rssi<-120||r.min_rssi>0||r.pattern_len>16)return false;
    if(bool(r.ad_type)!=bool(r.pattern_len))return false;
    switch(r.ad_type){case 0:case 0xff:case 0x16:case 0x21:case 0x20:case 0x02:case 0x03:case 0x06:case 0x07:break;default:return false;}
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
    if(loaded)return;
    rules=static_cast<BleSignature*>(tw_memory::allocate(MemoryOwner::BLEAudit,BLE_SIGNATURE_MAX*sizeof(BleSignature)));
    if(!rules)return;
    history=static_cast<BleSignatureAlert*>(tw_memory::allocate(MemoryOwner::BLEAudit,BLE_ALERT_MAX*sizeof(BleSignatureAlert)));
    if(!history){tw_memory::release(MemoryOwner::BLEAudit,rules,BLE_SIGNATURE_MAX*sizeof(BleSignature));rules=nullptr;return;}
    for(unsigned i=0;i<BLE_SIGNATURE_MAX;++i)new(rules+i) BleSignature{};
    for(unsigned i=0;i<BLE_ALERT_MAX;++i)new(history+i) BleSignatureAlert{};
    auto release=[&]{loaded=false;count=alerts=head=0;tw_memory::release(MemoryOwner::BLEAudit,rules,BLE_SIGNATURE_MAX*sizeof(BleSignature));tw_memory::release(MemoryOwner::BLEAudit,history,BLE_ALERT_MAX*sizeof(BleSignatureAlert));rules=nullptr;history=nullptr;};
    Preferences p;const bool flags_available=p.begin("ble-signatures",true);
    FlashPreferences files;if(!files.begin("ble-signatures",true)){p.end();release();return;}
    auto raw=files.getString("rules","");
    selected_builtins=flags_available?p.getUInt("builtins",0)&BLE_BUILTIN_ALL:0;
    keep_history=flags_available&&p.getBool("keep-history",false);vibrate=!flags_available||p.getBool("vibrate",true);
    save_failed=false;if(keep_history){auto saved=files.getString("history","");restore_history(saved.c_str());}
    p.end();
    if(!files.good()||save_failed||raw.length()>3071){release();return;}loaded=true;
    TextBuffer storage(3072);auto* buf=storage.data;if(!buf){release();return;}raw.toCharArray(buf,storage.size);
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
    ble_signatures_load();if(!loaded||i>count||i>=BLE_SIGNATURE_MAX||!ble_signature_valid(value)||monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));copy[i]=value;
    unsigned n=i==count?count+1:count;
    if(!persist(copy,n))return false;memcpy(rules,copy,sizeof(copy));count=n;return true;
}
bool ble_signatures_remove(unsigned i){
    ble_signatures_load();if(!loaded||i>=count||monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));
    for(unsigned j=i;j+1<count;++j)copy[j]=copy[j+1];
    if(!persist(copy,count-1))return false;
    memcpy(rules,copy,sizeof(copy));--count;return true;
}
bool ble_signatures_select_all(bool enable){
    ble_signatures_load();if(!loaded||monitoring)return false;
    BleSignature copy[BLE_SIGNATURE_MAX];memcpy(copy,rules,sizeof(copy));
    for(unsigned i=0;i<count;++i)copy[i].enabled=enable;
    if(!persist(copy,count))return false;memcpy(rules,copy,sizeof(copy));return true;
}
bool ble_signatures_replace(const BleSignature* items,unsigned n){
    ble_signatures_load();if(!loaded||monitoring||n>BLE_SIGNATURE_MAX||(n&&!items))return false;
    for(unsigned i=0;i<n;++i)if(!ble_signature_valid(items[i]))return false;
    if(!persist(items,n))return false;
    if(n)memmove(rules,items,n*sizeof(BleSignature));count=n;return true;
}
uint32_t ble_signatures_builtin_selection(){ble_signatures_load();return selected_builtins;}
bool ble_signatures_select_builtins(uint32_t mask){
    ble_signatures_load();if(!loaded||monitoring||mask&~BLE_BUILTIN_ALL)return false;
    Preferences p;if(!p.begin("ble-signatures",false))return false;
    bool ok=p.putUInt("builtins",mask)==sizeof(uint32_t);p.end();if(ok)selected_builtins=mask;return ok;
}
bool ble_signatures_monitoring(){return monitoring;}
bool ble_signatures_start(){
    if(!tool_policy_enabled("tool:ble-audit/scanner"))return false;
    ble_signatures_load();if(!loaded)return false;if(monitoring)return true;
    bool any=selected_builtins!=0;for(unsigned i=0;i<count;++i)any|=rules[i].enabled;
    if(!any)return false;
    memset(seen,0,sizeof(seen));monitoring=true;return true;
}
void ble_signatures_stop(){monitoring=false;save_history();}
namespace {
void alert(unsigned index,const char* label,int rssi,uint32_t now){
    if(seen[index]&&uint32_t(now-last[index])<cooldown)return;
    seen[index]=true;last[index]=now;
    head=(head+1)%BLE_ALERT_MAX;auto& a=history[head];
    a={};snprintf(a.label,sizeof(a.label),"%s",label);a.rssi=int8_t(rssi);a.seen_ms=now;
    const auto clock=status_cache_snapshot();
    if(clock.clock_valid&&clock.utc.tm_year>=120&&clock.utc.tm_year<=199){
        auto utc=clock.utc;utc.tm_sec+=int32_t(now-clock.clock_at)/1000;mktime(&utc);
        strftime(a.utc,sizeof(a.utc),"%Y-%m-%dT%H:%M:%SZ",&utc);
    }
    if(keep_history)dirty=true;
    if(alerts<BLE_ALERT_MAX)++alerts;++revision;
}
}
void ble_signatures_observe(const uint8_t* adv,size_t len,int rssi,uint32_t now){
    if(!monitoring)return;
    if(selected_builtins){
        uint32_t matches=ble_builtin_matches(adv,len)&selected_builtins;
        for(unsigned i=0;i<BLE_BUILTIN_COUNT;++i)if(matches&(1u<<i))alert(BLE_SIGNATURE_MAX+i,ble_builtin_label(BleBuiltin(i)),rssi,now);
    }
    for(unsigned i=0;i<count;++i){
        const auto& r=rules[i];
        if(r.enabled&&!(seen[i]&&uint32_t(now-last[i])<cooldown)&&ble_signature_matches(r,adv,len,rssi))alert(i,r.label,rssi,now);
    }
}
unsigned ble_signatures_alert_count(){ble_signatures_load();return alerts;}
const BleSignatureAlert* ble_signatures_alert(unsigned i){return i<alerts?&history[(head+BLE_ALERT_MAX-i)%BLE_ALERT_MAX]:nullptr;}
uint32_t ble_signatures_alert_revision(){return revision;}
bool ble_signatures_clear_alerts(){
    ble_signatures_load();if(!loaded)return false;
    if(keep_history){
        FlashPreferences p;if(!p.begin("ble-signatures",false))return false;
        bool ok=p.remove("history");p.end();if(!ok)return false;
    }
    alerts=0;dirty=false;save_failed=false;++revision;return true;
}
bool ble_signatures_keep_history(){ble_signatures_load();return keep_history;}
bool ble_signatures_set_keep_history(bool on){
    ble_signatures_load();if(!loaded)return false;if(on==keep_history)return true;
    Preferences p;if(!p.begin("ble-signatures",false))return false;
    // Remove the old snapshot before changing the preference, including on enable.
    FlashPreferences files;if(!files.begin("ble-signatures",false))return false;
    bool ok=files.remove("history")&&p.putBool("keep-history",on)>0;p.end();
    if(!ok)return false;
    keep_history=on;dirty=on&&alerts;save_failed=false;return save_history();
}
bool ble_signatures_vibrate(){ble_signatures_load();return vibrate;}
bool ble_signatures_set_vibrate(bool on){
    ble_signatures_load();if(!loaded)return false;Preferences p;if(!p.begin("ble-signatures",false))return false;
    bool ok=p.putBool("vibrate",on)>0;p.end();if(ok)vibrate=on;return ok;
}
void ble_signatures_service(uint32_t now){
    if(keep_history&&dirty&&uint32_t(now-last_flush)>=30000){last_flush=now;save_history();}
}
bool ble_signatures_history_save_failed(){return save_failed;}
#ifdef TWATCH_SIMULATOR
void ble_signatures_sim_reboot(){
    tw_memory::release(MemoryOwner::BLEAudit,rules,BLE_SIGNATURE_MAX*sizeof(BleSignature));rules=nullptr;
    tw_memory::release(MemoryOwner::BLEAudit,history,BLE_ALERT_MAX*sizeof(BleSignatureAlert));history=nullptr;
    loaded=monitoring=keep_history=dirty=save_failed=false;vibrate=true;count=alerts=head=revision=last_flush=selected_builtins=0;
    memset(seen,0,sizeof(seen));ble_signatures_load();
}
#endif
