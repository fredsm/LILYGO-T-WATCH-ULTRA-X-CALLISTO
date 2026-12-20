#include "flash_preferences.h"
#include "internal_flash_gate.h"
#include "storage_manager.h"
#include "startup_trace.h"
#include <FFat.h>
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <bitset>
#ifndef TWATCH_SIMULATOR
#include <nvs.h>
#endif

namespace {
struct Spec {const char* ns;const char* key;uint32_t max;bool text=false;};
constexpr Spec specs[]={
    {"map-catalog","active",192},{"map-catalog","scope",1540},{"map-catalog","rules",25602},
    {"map-catalog","settings",32768},{"map-catalog","collections",1556},
    {"map-catalog","profile0",32768},{"map-catalog","profile1",32768},{"map-catalog","profile2",32768},{"map-catalog","profile3",32768},
    {"map-online","config",525},{"map-online","provider2",525},{"map-routing","delegate",392},{"map-search","provider",392},
    {"gps-external","provider",377},
    {"nfc_profiles","profiles",4000,true},{"nfc_profiles","protected",4071},
    {"ble-signatures","rules",3072,true},{"ble-signatures","history",1600,true},
    {"crashlog","c0",348},{"crashlog","c1",348},{"crashlog","c2",348},{"crashlog","c3",348},{"crashlog","c4",348},
    {"crashlog","c5",348},{"crashlog","c6",348},{"crashlog","c7",348},{"crashlog","c8",348},{"crashlog","c9",348},
};
constexpr unsigned count=sizeof(specs)/sizeof(*specs);
std::bitset<count> seen_this_boot; // accessed under InternalFlashLease
std::bitset<count> migrated_this_boot;
unsigned maintenance_index=0;uint32_t maintenance_at=0;bool maintenance_started=false;
constexpr uint32_t magic=0x31565046,none=UINT32_MAX;
struct Header {uint32_t magic,seq,size,hash,legacy_size,legacy_hash,deleted,check;};
static_assert(sizeof(Header)==32,"Flash preference header");
enum class Result {Missing,Ok,Error};
uint32_t hash(const void* data,size_t n,uint32_t h=2166136261u){auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
const Spec* spec(const char* ns,const char* key){if(!ns||!key)return nullptr;for(auto& s:specs)if(!strcmp(ns,s.ns)&&!strcmp(key,s.key))return &s;return nullptr;}
void path(const Spec& s,const char* ext,char (&out)[80]){snprintf(out,sizeof(out),"/Settings/kv-%s-%s.%s",s.ns,s.key,ext);}
struct Buffer {uint8_t* data=nullptr;size_t size=0;~Buffer(){if(data){volatile uint8_t* p=data;for(size_t i=0;i<size;++i)p[i]=0;std::free(data);}}bool alloc(size_t n){data=static_cast<uint8_t*>(storage_allocate(n));size=data?n:0;return data!=nullptr;}};
Result legacy(const Spec& s,Buffer& b,size_t& n){
    n=0;
#ifdef TWATCH_SIMULATOR
    Preferences p;if(!p.begin(s.ns,true))return Result::Error;if(!p.isKey(s.key))return Result::Missing;
    if(s.text){auto v=p.getString(s.key,"");n=v.length()+1;if(n>s.max||!b.alloc(n))return Result::Error;memcpy(b.data,v.c_str(),n);}
    else {n=p.getBytesLength(s.key);if(!n||n>s.max||!b.alloc(n)||p.getBytes(s.key,b.data,n)!=n)return Result::Error;}
#else
    nvs_handle_t h;auto e=nvs_open(s.ns,NVS_READONLY,&h);if(e==ESP_ERR_NVS_NOT_FOUND)return Result::Missing;if(e!=ESP_OK)return Result::Error;
    e=s.text?nvs_get_str(h,s.key,nullptr,&n):nvs_get_blob(h,s.key,nullptr,&n);
    if(e==ESP_ERR_NVS_NOT_FOUND){nvs_close(h);return Result::Missing;}
    if(e!=ESP_OK||!n||n>s.max||!b.alloc(n)){nvs_close(h);return Result::Error;}
    size_t len=n;e=s.text?nvs_get_str(h,s.key,reinterpret_cast<char*>(b.data),&len):nvs_get_blob(h,s.key,b.data,&len);nvs_close(h);
    if(e!=ESP_OK||len!=n)return Result::Error;
#endif
    return Result::Ok;
}
bool erase_legacy(const Spec& s){
#ifdef TWATCH_SIMULATOR
    Preferences p;if(!p.begin(s.ns,false))return false;return !p.isKey(s.key)||p.remove(s.key);
#else
    nvs_handle_t h;auto e=nvs_open(s.ns,NVS_READONLY,&h);if(e==ESP_ERR_NVS_NOT_FOUND)return true;if(e!=ESP_OK)return false;
    size_t len=0;e=s.text?nvs_get_str(h,s.key,nullptr,&len):nvs_get_blob(h,s.key,nullptr,&len);nvs_close(h);
    if(e==ESP_ERR_NVS_NOT_FOUND)return true;if(e!=ESP_OK)return false;
    e=nvs_open(s.ns,NVS_READWRITE,&h);if(e!=ESP_OK)return false;
    e=nvs_erase_key(h,s.key);if(e==ESP_ERR_NVS_NOT_FOUND)e=ESP_OK;if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);return e==ESP_OK;
#endif
}
bool valid_header(const Header& h,const Spec& s){return h.magic==magic&&h.seq&&h.size<=s.max&&h.deleted<=1&&(h.deleted?h.size==0:h.size>0)&&(h.legacy_size==none||(h.legacy_size>0&&h.legacy_size<=s.max))&&h.check==hash(&h,offsetof(Header,check));}
Result header(const Spec& s,const char* ext,Header& h){char p[80];path(s,ext,p);if(!FFat.exists(p))return Result::Missing;
    auto f=FFat.open(p,FILE_READ);bool ok=f&&!f.isDirectory()&&f.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&valid_header(h,s)&&f.size()==sizeof(h)+h.size;f.close();return ok?Result::Ok:Result::Error;}
bool read(const Spec& s,const char* ext,const Header& h,void* out=nullptr,const void* expected=nullptr){char p[80];path(s,ext,p);auto f=FFat.open(p,FILE_READ);Header actual{};
    if(!f||f.read(reinterpret_cast<uint8_t*>(&actual),sizeof(actual))!=sizeof(actual)||memcmp(&actual,&h,sizeof(h))||f.size()!=sizeof(h)+h.size)return false;
    uint8_t scratch[256];uint32_t check=2166136261u;size_t pos=0;
    while(pos<h.size){size_t n=h.size-pos;if(n>sizeof(scratch))n=sizeof(scratch);auto* dest=out?static_cast<uint8_t*>(out)+pos:scratch;if(f.read(dest,n)!=n||(expected&&memcmp(dest,static_cast<const uint8_t*>(expected)+pos,n)))return false;check=hash(dest,n,check);pos+=n;}
    return check==h.hash;
}
const char* slot(unsigned i){return i?"b":"a";}
bool publish(const Spec& s,unsigned target,Header h,const void* data){
    if(!FFat.exists("/Settings")&&!FFat.mkdir("/Settings"))return false;
    char tmp[80],dest[80];path(s,"tmp",tmp);path(s,slot(target),dest);
    if(FFat.exists(tmp)&&!FFat.remove(tmp))return false;
    h.check=hash(&h,offsetof(Header,check));auto f=FFat.open(tmp,FILE_WRITE);if(!f)return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h)&&(!h.size||f.write(static_cast<const uint8_t*>(data),h.size)==h.size);f.flush();f.close();
    if(!ok||!read(s,"tmp",h,nullptr,data))return false;
    if(FFat.exists(dest)&&!FFat.remove(dest))return false;
    if(!FFat.rename(tmp,dest))return false;
    return read(s,slot(target),h,nullptr,data);
}
bool marker_ready(const Spec& s){
    char p[80];path(s,"init",p);if(FFat.exists(p))return true;
    // Presence is evidence of a committed store. A partial marker also
    // prevents stale fallback if both data slots disappear later.
    auto f=FFat.open(p,FILE_WRITE);if(!f)return false;bool ok=f.write(reinterpret_cast<const uint8_t*>(&magic),sizeof(magic))==sizeof(magic);f.flush();f.close();
    uint32_t check=0;f=FFat.open(p,FILE_READ);return ok&&f&&f.size()==sizeof(check)&&f.read(reinterpret_cast<uint8_t*>(&check),sizeof(check))==sizeof(check)&&check==magic;
}
struct State {Header h{};unsigned active=0;};
Result current(const Spec& s,State& st){
    Header a{},b{};auto ra=header(s,"a",a),rb=header(s,"b",b);
    if(ra==Result::Error||rb==Result::Error)return Result::Error;
    if(ra==Result::Missing&&rb==Result::Missing){
        char marker[80];path(s,"init",marker);if(FFat.exists(marker))return Result::Error;
        // Only a first publication can be recovered with no committed slot.
        Header staged{};if(header(s,"tmp",staged)==Result::Ok){if(staged.seq!=1||!read(s,"tmp",staged))return Result::Error;char tmp[80],dest[80];path(s,"tmp",tmp);path(s,"a",dest);if(!FFat.rename(tmp,dest)||!marker_ready(s))return Result::Error;st.h=staged;seen_this_boot.set(&s-specs);migrated_this_boot.set(&s-specs);return Result::Ok;}
        Buffer old;size_t n=0;auto r=legacy(s,old,n);if(r!=Result::Ok)return r;
        Header h{magic,1,uint32_t(n),hash(old.data,n),uint32_t(n),hash(old.data,n),0,0};h.check=hash(&h,offsetof(Header,check));
        seen_this_boot.set(&s-specs);migrated_this_boot.set(&s-specs);if(!publish(s,0,h,old.data)||!marker_ready(s))return Result::Error;st.h=h;return Result::Ok;
    }
    if(ra==Result::Ok&&rb==Result::Ok){
        st.active=b.seq>a.seq?1:0;st.h=st.active?b:a;const auto& other=st.active?a:b;
        if(st.h.seq-other.seq!=1)return Result::Error;
        if(st.h.deleted&&!other.deleted){
            // Finish an interrupted deletion before reporting absence: do
            // not retain a live plaintext predecessor beneath a tombstone.
            if(st.h.seq==UINT32_MAX||!read(s,slot(st.active),st.h))return Result::Error;
            auto next=st.h;++next.seq;next.check=hash(&next,offsetof(Header,check));
            if(!publish(s,1-st.active,next,nullptr))return Result::Error;st.active=1-st.active;st.h=next;
        }
    }else{
        st.active=ra==Result::Ok?0:1;st.h=st.active?b:a;
        Header stage{};auto pending=header(s,"tmp",stage);
        if(pending==Result::Ok){
            if(st.h.seq==UINT32_MAX||stage.seq!=st.h.seq+1||!read(s,"tmp",stage))return Result::Error;
            char tmp[80],dest[80];path(s,"tmp",tmp);path(s,slot(1-st.active),dest);if(!FFat.rename(tmp,dest))return Result::Error;st.active=1-st.active;st.h=stage;
        }else if(st.h.seq!=1||st.active!=0)return Result::Error;
    }
    return marker_ready(s)?Result::Ok:Result::Error;
}
// Reclaim only a byte-for-byte identified legacy source from a previous
// boot, after validating the authoritative FFat payload. A changed legacy
// record (e.g. downgrade) is never removed automatically.
void cleanup(const Spec& s,const Header& h){
    const auto index=&s-specs;if(seen_this_boot.test(index))return;seen_this_boot.set(index);
    if(h.legacy_size==none)return;Buffer old;size_t n=0;
    if(legacy(s,old,n)==Result::Ok&&n==h.legacy_size&&hash(old.data,n)==h.legacy_hash)erase_legacy(s);
}
bool mount(){return FFat.begin(false,"/fs");}
bool change(const Spec& s,const void* data,size_t n,bool deleted){
    State st;auto r=current(s,st);if(r==Result::Error||n>s.max||(!deleted&&!n))return false;
    if(r==Result::Ok&&!read(s,slot(st.active),st.h))return false;
    if(deleted&&r==Result::Missing)return true;
    if(r==Result::Ok&&!deleted&&!st.h.deleted&&st.h.size==n&&st.h.hash==hash(data,n)&&read(s,slot(st.active),st.h,nullptr,data))return true;
    if(r==Result::Ok&&deleted&&st.h.deleted){
        Header older{};if(header(s,slot(1-st.active),older)==Result::Ok&&older.deleted&&read(s,slot(1-st.active),older))return erase_legacy(s);
    }
    if(st.h.seq==UINT32_MAX)return false;
    Header h{magic,st.h.seq+1,uint32_t(n),hash(data,n),r==Result::Ok?st.h.legacy_size:none,r==Result::Ok?st.h.legacy_hash:0,unsigned(deleted),0};
    unsigned target=r==Result::Ok?1-st.active:0;
    if(!publish(s,target,h,data)||!marker_ready(s))return false;
    // The tombstone is durable before the original is removed. On explicit
    // deletion, purge the inactive plaintext copy as well by replacing it
    // with another tombstone; no live deleted payload is kept in FFat.
    if(deleted){
        if(h.seq==UINT32_MAX)return false;++h.seq;if(!publish(s,1-target,h,nullptr))return false;
        if(!erase_legacy(s))return false;
    }
    return true;
}
}
bool FlashPreferences::begin(const char* ns,bool ro){ns_=ns;readonly_=ro;healthy_=true;InternalFlashLease gate;return healthy_=gate&&mount();}
bool FlashPreferences::isKey(const char* key){
    auto* s=spec(ns_,key);InternalFlashLease gate;State st;if(!s||!gate||!mount()){healthy_=false;return true;}
    auto r=current(*s,st);if(r==Result::Error){healthy_=false;return true;}if(r==Result::Ok&&st.h.deleted){if(!read(*s,slot(st.active),st.h)){healthy_=false;return true;}cleanup(*s,st.h);}return r==Result::Ok&&!st.h.deleted;
}
size_t FlashPreferences::getBytesLength(const char* key){
    auto* s=spec(ns_,key);InternalFlashLease gate;State st;if(!s||!gate||!mount()){healthy_=false;return 0;}
    auto r=current(*s,st);if(r==Result::Error)healthy_=false;return r==Result::Ok&&!st.h.deleted?st.h.size:0;
}
size_t FlashPreferences::getBytes(const char* key,void* dest,size_t n){
    auto* s=spec(ns_,key);InternalFlashLease gate;State st;if(!s||!gate||!mount()){healthy_=false;return 0;}
    auto r=current(*s,st);if(r==Result::Missing||(r==Result::Ok&&st.h.deleted))return 0;
    if(r!=Result::Ok||!dest||st.h.size>n||!read(*s,slot(st.active),st.h,dest)){healthy_=false;return 0;}
    cleanup(*s,st.h);return st.h.size;
}
size_t FlashPreferences::putBytes(const char* key,const void* src,size_t n){
    auto* s=spec(ns_,key);InternalFlashLease gate;
#ifdef TWATCH_SIMULATOR
    if(sim_flash_preferences_fail_key&&!strcmp(sim_flash_preferences_fail_key,key))return 0;
#endif
    if(!healthy_||readonly_||!s||!gate||!mount()||!src||!change(*s,src,n,false)){healthy_=false;return 0;}return n;
}
String FlashPreferences::getString(const char* key,const char* fallback){
    const size_t n=getBytesLength(key);if(!n)return String(fallback);Buffer b;if(!b.alloc(n)||getBytes(key,b.data,n)!=n||b.data[n-1]||memchr(b.data,0,n-1)){healthy_=false;return String(fallback);}
    String value(reinterpret_cast<const char*>(b.data));if(value.length()!=n-1)healthy_=false;return value;
}
size_t FlashPreferences::putString(const char* key,const char* value){if(!value)return 0;size_t n=strlen(value)+1;return putBytes(key,value,n)==n?n-1:0;}
bool FlashPreferences::remove(const char* key){auto* s=spec(ns_,key);InternalFlashLease gate;
#ifdef TWATCH_SIMULATOR
    if(sim_flash_preferences_fail_remove_key&&!strcmp(sim_flash_preferences_fail_remove_key,key))return false;
#endif
    if(!healthy_||readonly_||!s||!gate||!mount()||!change(*s,nullptr,0,true)){healthy_=false;return false;}return true;
}
bool FlashPreferences::migrated_this_boot(const char* key) const{auto* s=spec(ns_,key);InternalFlashLease gate;return !s||!gate||::migrated_this_boot.test(s-specs);}
void flash_preferences_service(){
    // Optional tools may never be opened after upgrade. Retire their exact
    // legacy payloads in bounded idle slices, not during early boot. NFC
    // follows its authorized storage path; crash archive owns its own ring.
    if(startup_trace_active()||maintenance_index>=count)return;
    const auto now=millis();if(maintenance_started&&uint32_t(now-maintenance_at)<300)return;
    maintenance_started=true;maintenance_at=now;
    const auto& s=specs[maintenance_index];if(!strcmp(s.ns,"nfc_profiles")||!strcmp(s.ns,"crashlog")){++maintenance_index;return;}
    InternalFlashLease gate;if(!gate||!mount())return;
    State st;const auto r=current(s,st);if(r==Result::Ok&&read(s,slot(st.active),st.h))cleanup(s,st.h);
    ++maintenance_index;
}
#ifdef TWATCH_SIMULATOR
void flash_preferences_sim_reboot(){seen_this_boot.reset();migrated_this_boot.reset();maintenance_index=0;maintenance_started=false;}
#endif
