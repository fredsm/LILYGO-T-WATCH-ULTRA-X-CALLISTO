#include "nfc_profiles.h"
#include "memory_manager.h"
#include "secure_storage.h"
#include "storage_manager.h"
#include <new>
#include "tool_policy.h"
#include <Preferences.h>
#include <string>
#include <cstring>
#include <cstdio>

namespace {
NfcProfile* profiles=nullptr;
constexpr size_t profile_bytes=NFC_PROFILE_LIMIT*sizeof(NfcProfile);
struct ProfileCopy {
    NfcProfile* p=static_cast<NfcProfile*>(tw_memory::allocate(MemoryOwner::NFC,profile_bytes));
    ProfileCopy(){if(p)for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)new(p+i) NfcProfile(profiles[i]);}
    ~ProfileCopy(){if(p){memset(static_cast<void*>(p),0,profile_bytes);tw_memory::release(MemoryOwner::NFC,p,profile_bytes);}}
};
bool loaded=false,healthy=false;
ToolId loaded_caller=ToolId::Count;uint32_t loaded_epoch=0,loaded_media=0;
bool printable(const char* s,size_t max,bool multiline){
    size_t n=strnlen(s,max+1);if(!n||n>max)return false;
    for(size_t i=0;i<n;++i){unsigned char c=s[i];if((c<32&&!(multiline&&(c=='\n'||c=='\r'||c=='\t')))||c==127)return false;}
    return true;
}
void encode(std::string& out,const char* s){
    const char* digits="0123456789ABCDEF";for(;*s;++s){unsigned char c=*s;out+=digits[c>>4];out+=digits[c&15];}
}
int digit(char c){if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;return -1;}
bool decode(const std::string& s,char* out,size_t cap){
    if(s.empty()||s.size()%2||s.size()/2>=cap)return false;
    for(size_t i=0;i<s.size();i+=2){int a=digit(s[i]),b=digit(s[i+1]);if(a<0||b<0||!(a||b))return false;out[i/2]=char(a*16+b);}
    out[s.size()/2]=0;return true;
}
bool persist(const NfcProfile* next){
    std::string data="v1\n";
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)if(next[i].name[0]){
        data+=char('0'+i);data+=next[i].kind==NfcPayloadKind::Text?'T':'U';data+=':';
        encode(data,next[i].name);data+=':';encode(data,next[i].payload);data+='\n';
    }
    if(data.size()>=4000)return false;
    bool ok=secure_storage::write_profiles(data)==vault::Result::Ok;
    if(!data.empty())encryption::clear(&data[0],data.size());
    if(ok)for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)profiles[i]=next[i];return ok;
}
bool ready(ToolId caller){
    if(caller!=ToolId::NfcSaved&&caller!=ToolId::NfcEmulator)return false;
    return loaded&&loaded_caller==caller&&loaded_epoch==vault::session_epoch()&&loaded_media==storage_stats().media_generation&&tool_policy_enabled(tool_catalog_entry(unsigned(caller))->reference)?healthy:nfc_profiles_load(caller);
}
}
bool nfc_profile_valid(const NfcProfile& p){
    if(!printable(p.name,NFC_PROFILE_NAME_MAX,false)||!printable(p.payload,NFC_PROFILE_PAYLOAD_MAX,p.kind==NfcPayloadKind::Text))return false;
    if(p.kind==NfcPayloadKind::Text)return true;
    if(p.kind!=NfcPayloadKind::Uri)return false;
    const char* host=nullptr;
    if(!strncmp(p.payload,"https://",8))host=p.payload+8;else if(!strncmp(p.payload,"http://",7))host=p.payload+7;
    if(!host||!*host||*host=='/'||*host=='?'||*host=='#')return false;
    for(const char* c=p.payload;*c;++c)if(*c==' '||*c=='\\')return false;
    return true;
}
void nfc_profiles_clear_cache(){
    if(profiles){encryption::clear(profiles,profile_bytes);tw_memory::release(MemoryOwner::NFC,profiles,profile_bytes);profiles=nullptr;}
    loaded=false;healthy=false;
}
bool nfc_profiles_load(ToolId caller){
    healthy=false;
    if(!profiles){
        profiles=static_cast<NfcProfile*>(tw_memory::allocate(MemoryOwner::NFC,profile_bytes));
        if(!profiles)return false;
        for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)new(profiles+i) NfcProfile{};
    }
    loaded=true;loaded_caller=caller;loaded_epoch=vault::session_epoch();loaded_media=storage_stats().media_generation;
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)profiles[i]=NfcProfile{};
    std::string data;
    if(secure_storage::read_profiles(caller,data)!=vault::Result::Ok)return false;
    struct Wipe {std::string& data;~Wipe(){if(!data.empty())encryption::clear(&data[0],data.size());}} wipe{data};
    if(data.size()>=4000||data.compare(0,3,"v1\n"))return false;
    for(size_t pos=3;pos<data.size();){
        size_t end=data.find('\n',pos),sep=data.find(':',pos+3);
        if(end==std::string::npos||end-pos<6||sep==std::string::npos||sep>=end||data[pos]<'0'||data[pos]>'7'||data[pos+2]!=':')return false;
        unsigned i=data[pos]-'0';auto& profile=profiles[i];
        if(profile.name[0]||(data[pos+1]!='T'&&data[pos+1]!='U'))return false;
        profile.kind=data[pos+1]=='T'?NfcPayloadKind::Text:NfcPayloadKind::Uri;
        if(!decode(data.substr(pos+3,sep-pos-3),profile.name,sizeof(profile.name))||!decode(data.substr(sep+1,end-sep-1),profile.payload,sizeof(profile.payload))||!nfc_profile_valid(profile))return false;
        for(unsigned j=0;j<NFC_PROFILE_LIMIT;++j)if(j!=i&&profiles[j].name[0]&&!strcmp(profiles[j].name,profile.name))return false;
        pos=end+1;
    }
    healthy=true;return true;
}
bool nfc_profile_get(unsigned slot,NfcProfile& profile,ToolId caller){
    if(!ready(caller)||slot>=NFC_PROFILE_LIMIT||!profiles[slot].name[0]){encryption::clear(&profile,sizeof(profile));return false;}
    profile=profiles[slot];return true;
}
int nfc_profile_save(int slot,const NfcProfile& profile){
    if(!tool_policy_enabled("tool:nfc/saved")||!ready(ToolId::NfcSaved)||!nfc_profile_valid(profile)||slot< -1||slot>=int(NFC_PROFILE_LIMIT))return -1;
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)if(int(i)!=slot&&profiles[i].name[0]&&!strcmp(profiles[i].name,profile.name))return -1;
    if(slot<0){for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i)if(!profiles[i].name[0]){slot=i;break;}}
    if(slot<0)return -1;
    ProfileCopy next;if(!next.p)return -1;next.p[slot]=profile;
    return persist(next.p)?slot:-1;
}
bool nfc_profile_remove(unsigned slot){
    if(!tool_policy_enabled("tool:nfc/saved")||!ready(ToolId::NfcSaved)||slot>=NFC_PROFILE_LIMIT||!profiles[slot].name[0])return false;
    ProfileCopy next;if(!next.p)return false;next.p[slot]=NfcProfile{};
    return persist(next.p);
}
bool nfc_profile_from_read(const NfcReadResult& read,NfcProfile& profile){
    if(read.status!=NfcReadStatus::Ok||read.record_count>1||!read.payload_complete||!read.payload_length||read.payload_length>NFC_PROFILE_PAYLOAD_MAX||memchr(read.payload,0,read.payload_length))return false;
    NfcProfile candidate=profile;candidate.kind=read.payload_kind;
    memcpy(candidate.payload,read.payload,read.payload_length);candidate.payload[read.payload_length]=0;
    if(!nfc_profile_valid(candidate))return false;
    profile=candidate;return true;
}
