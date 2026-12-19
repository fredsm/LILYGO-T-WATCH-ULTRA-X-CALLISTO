#include "nfc_profiles.h"
#include "memory_manager.h"
#include "secure_storage.h"
#include "storage_manager.h"
#include "nfc_ndef.h"
#include <SD.h>
#include <new>
#include "tool_policy.h"
#include <Preferences.h>
#include <string>
#include <cstring>
#include <cstdio>
#include <initializer_list>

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
bool decode(const char* s,size_t size,char* out,size_t cap){
    if(!size||size%2||size/2>=cap)return false;
    for(size_t i=0;i<size;i+=2){int a=digit(s[i]),b=digit(s[i+1]);if(a<0||b<0||!(a||b))return false;out[i/2]=char(a*16+b);}
    out[size/2]=0;return true;
}
bool decode(const std::string& s,char* out,size_t cap){return decode(s.data(),s.size(),out,cap);}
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
    if(!host){
        for(const char* scheme:{"tel:","mailto:","sms:","geo:"})if(!strncmp(p.payload,scheme,strlen(scheme))){host=p.payload+strlen(scheme);break;}
    }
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
    if(read.status!=NfcReadStatus::Ok||read.record_count!=1||!read.payload_complete||!read.payload_length||read.payload_length>NFC_PROFILE_PAYLOAD_MAX||memchr(read.payload,0,read.payload_length))return false;
    NfcProfile candidate=profile;candidate.kind=read.payload_kind;
    memcpy(candidate.payload,read.payload,read.payload_length);candidate.payload[read.payload_length]=0;
    if(!nfc_profile_valid(candidate))return false;
    profile=candidate;return true;
}

namespace nfc_library {
using secure_storage::Dataset;
using vault::Result;
bool valid_name(const char* p){
    if(!p)return false;size_t n=strnlen(p,NFC_PROFILE_NAME_MAX+1);
    if(!n||n>NFC_PROFILE_NAME_MAX||p[0]==' '||p[n-1]==' ')return false;
    for(;*p;++p)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p==' '||*p=='_'||*p=='-'))return false;
    return true;
}
static bool path(const char* group,const char* name,char (&out)[96]){
    if(!valid_name(group)||!valid_name(name))return false;
    snprintf(out,sizeof(out),"/nfc/profiles/%s/%s.nfc",group,name);return true;
}
static void wipe_data(std::string& s){if(!s.empty())encryption::clear(&s[0],s.size());s.clear();}
static bool decode_native(const char* name,const std::string& data,NfcProfile& p){
    p={};
    if(!valid_name(name)||data.size()<=16||data.size()>512||data.compare(0,13,"CALLISTO-NFC1")||data[13]!='\n'||(data[14]!='T'&&data[14]!='U')||data[15]!=':')return false;
    p.kind=data[14]=='T'?NfcPayloadKind::Text:NfcPayloadKind::Uri;strcpy(p.name,name);
    if(decode(data.data()+16,data.size()-16,p.payload,sizeof(p.payload))&&nfc_profile_valid(p))return true;
    encryption::clear(&p,sizeof(p));p={};return false;
}
static void encode_native(const NfcProfile& p,std::string& data){
    data="CALLISTO-NFC1\n";data+=p.kind==NfcPayloadKind::Text?'T':'U';data+=':';encode(data,p.payload);
}
static bool read_import(const char* name,const char* ext,bool from_exports,std::string& data){
    if(!valid_name(name)||!tool_policy_enabled("tool:nfc/saved"))return false;
    char file[64];snprintf(file,sizeof(file),"/nfc/%s/%s%s",from_exports?"exports":"imports",name,ext);
    const auto gen=storage_stats().media_generation,epoch=vault::session_epoch();
    bool ok=false;
    if(from_exports)ok=secure_storage::read_nfc_file(Dataset::NfcProfiles,file,data)==Result::Ok;
    else{
        StorageAccess access;if(!access)return false;auto f=SD.open(file,FILE_READ);
        if(f&&!f.isDirectory()&&f.size()&&f.size()<=512){data.resize(f.size());ok=f.read(reinterpret_cast<uint8_t*>(&data[0]),data.size())==data.size();}
        f.close();
    }
    if(!ok||gen!=storage_stats().media_generation||epoch!=vault::session_epoch()){wipe_data(data);return false;}
    return true;
}
bool list(const char* group,unsigned page,const char* filter,Page& out){
    out={};if(!tool_policy_enabled("tool:nfc/saved")||!valid_name(group)||page>1024)return false;
    StorageAccess access;if(!access)return false;
    char dir[64];snprintf(dir,sizeof(dir),"/nfc/profiles/%s",group);
    if(!SD.exists(dir))return true;
    unsigned skip=page*page_size;
    auto visit=[&](const char* entry,bool directory){
        if(directory||!entry)return true;
        size_t n=strlen(entry);
        // A recoverable committed version is discoverable even if interrupted
        // replacement left only the .secure-old file; never list partials.
        constexpr char old_suffix[]=".secure-old";
        if(n>sizeof(old_suffix)-1&&!strcmp(entry+n-sizeof(old_suffix)+1,old_suffix)){
            n-=sizeof(old_suffix)-1;char canonical[96];int written=snprintf(canonical,sizeof(canonical),"%s/%.*s",dir,int(n),entry);
            if(written<=0||size_t(written)>=sizeof(canonical)||SD.exists(canonical))return true;
        }
        if(n<=4||n>28||memcmp(entry+n-4,".nfc",4))return true;
        char name[25]{};memcpy(name,entry,n-4);if(!valid_name(name)||(filter&&*filter&&!strstr(name,filter)))return true;
        if(skip){--skip;return true;}if(out.count==page_size){out.more=true;return false;}
        strcpy(out.names[out.count++],name);return true;
    };
    return storage_visit_directory(dir,[](const char* n,bool d,void* v){return (*static_cast<decltype(visit)*>(v))(n,d);},&visit);
}
bool groups(unsigned page,Page& out){
    out={};if(!tool_policy_enabled("tool:nfc/saved")||page>1024)return false;
    StorageAccess access;if(!access)return false;
    if(!SD.exists("/nfc/profiles"))return true;
    unsigned skip=page*page_size;
    auto visit=[&](const char* name,bool directory){
        if(!directory||!valid_name(name))return true;
        if(skip){--skip;return true;}if(out.count==page_size){out.more=true;return false;}
        strcpy(out.names[out.count++],name);return true;
    };
    return storage_visit_directory("/nfc/profiles",[](const char* n,bool d,void* v){return (*static_cast<decltype(visit)*>(v))(n,d);},&visit);
}
bool load(const char* group,const char* name,NfcProfile& p){
    p={};char file[96];if(!path(group,name,file))return false;
    std::string data;auto rc=secure_storage::read_nfc_file(Dataset::NfcProfiles,file,data);
    bool ok=rc==Result::Ok&&decode_native(name,data,p);
    wipe_data(data);if(!ok)p={};return ok;
}
bool save(const char* group,const NfcProfile& p,bool replace){
    char file[96];if(!path(group,p.name,file)||!nfc_profile_valid(p))return false;
    {StorageAccess access;if(!access)return false;
     std::string old=std::string(file)+".secure-old",part=std::string(file)+".secure-part";
     if(!replace&&(SD.exists(file)||SD.exists(old.c_str())||SD.exists(part.c_str())))return false;}
    if(replace){NfcProfile prior;if(!load(group,p.name,prior))return false;encryption::clear(&prior,sizeof(prior));}
    std::string data;encode_native(p,data);
    const auto rc=secure_storage::write_nfc_file(Dataset::NfcProfiles,file,data.data(),data.size(),replace);wipe_data(data);
    return rc==Result::Ok;
}
bool remove(const char* group,const char* name){
    char file[96];NfcProfile prior;if(!path(group,name,file)||!load(group,name,prior))return false;
    encryption::clear(&prior,sizeof(prior));
    return secure_storage::remove_nfc_file(Dataset::NfcProfiles,file)==Result::Ok;
}
bool migrate_legacy(unsigned& copied){
    copied=0;if(!nfc_profiles_load(ToolId::NfcSaved)){nfc_profiles_clear_cache();return false;}
    bool ok=true;
    for(unsigned i=0;i<NFC_PROFILE_LIMIT;++i){
        NfcProfile p;if(!nfc_profile_get(i,p,ToolId::NfcSaved))continue;
        // Deterministic fallback retains content without treating old names as paths.
        if(!valid_name(p.name))snprintf(p.name,sizeof(p.name),"Slot-%u",i+1);
        NfcProfile check;
        if(load("Legacy",p.name,check)){
            if(check.kind!=p.kind||strcmp(check.payload,p.payload))ok=false;
        }else if(!save("Legacy",p)||!load("Legacy",p.name,check)||check.kind!=p.kind||strcmp(check.payload,p.payload))ok=false;
        if(ok)++copied;
        encryption::clear(&p,sizeof(p));encryption::clear(&check,sizeof(check));
        if(!ok)break;
    }
    nfc_profiles_clear_cache();return ok;
}
bool decode_import(const char* name,const void* data,size_t size,bool native,NfcProfile& p){
    p={};if(!valid_name(name)||!data||!size||size>512)return false;
    if(native){std::string bytes(static_cast<const char*>(data),size);bool ok=decode_native(name,bytes,p);wipe_data(bytes);return ok;}
    struct State {NfcProfile& p;unsigned count=0;bool ok=false;};State state{p};strcpy(p.name,name);
    bool ok=nfc_ndef::walk({static_cast<const uint8_t*>(data),size},[](const nfc_ndef::Record& r,void* ctx){
        auto& s=*static_cast<State*>(ctx);++s.count;nfc_ndef::Bytes value;const char* prefix=nullptr;
        if(nfc_ndef::text(r,value))s.p.kind=NfcPayloadKind::Text;
        else if(nfc_ndef::uri(r,prefix,value))s.p.kind=NfcPayloadKind::Uri;else return;
        size_t n=prefix?strlen(prefix):0;
        if(n+value.size>NFC_PROFILE_PAYLOAD_MAX||memchr(value.data,0,value.size))return;
        if(n)memcpy(s.p.payload,prefix,n);memcpy(s.p.payload+n,value.data,value.size);s.p.payload[n+value.size]=0;s.ok=true;
    },&state)&&state.count==1&&state.ok&&nfc_profile_valid(p);
    if(!ok){encryption::clear(&p,sizeof(p));p={};}return ok;
}
bool import_ndef(const char* name,NfcProfile& p,bool from_exports){
    p={};std::string bytes;if(!read_import(name,".ndef",from_exports,bytes))return false;
    bool ok=decode_import(name,bytes.data(),bytes.size(),false,p);wipe_data(bytes);return ok;
}
bool import_native(const char* name,NfcProfile& p,bool from_exports){
    p={};std::string data;if(!read_import(name,".nfc",from_exports,data))return false;
    bool ok=decode_native(name,data,p);wipe_data(data);return ok;
}
bool export_native(const NfcProfile& p){
    if(!valid_name(p.name)||!nfc_profile_valid(p))return false;
    char file[64];snprintf(file,sizeof(file),"/nfc/exports/%s.nfc",p.name);
    std::string data;encode_native(p,data);
    bool ok=secure_storage::write_nfc_file(Dataset::NfcProfiles,file,data.data(),data.size())==Result::Ok;
    wipe_data(data);return ok;
}
bool export_ndef(const NfcProfile& p){
    if(!valid_name(p.name)||!nfc_profile_valid(p))return false;
    uint8_t body[224],wire[240],type=p.kind==NfcPayloadKind::Text?'T':'U';size_t pos=0,used=0;
    if(type=='T'){body[pos++]=2;body[pos++]='e';body[pos++]='n';}else body[pos++]=0;
    size_t len=strlen(p.payload);memcpy(body+pos,p.payload,len);
    char file[64];snprintf(file,sizeof(file),"/nfc/exports/%s.ndef",p.name);
    bool available=false;{StorageAccess access;if(access)available=!SD.exists(file);}
    bool ok=available&&nfc_ndef::append(wire,sizeof(wire),used,{1,{&type,1},{},{body,pos+len}},true,true)&&
        secure_storage::write_nfc_file(Dataset::NfcProfiles,file,wire,used)==Result::Ok;
    encryption::clear(body,sizeof(body));encryption::clear(wire,sizeof(wire));return ok;
}
}
