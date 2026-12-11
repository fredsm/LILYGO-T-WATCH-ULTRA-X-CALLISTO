#include "package.h"
#include "json_reader.h"
#include "validation.h"
#include "requests.h"
#include <algorithm>
#include <cstring>
#include <limits>
namespace twatch::addons {
namespace {
bool letter(char c){return c>='a'&&c<='z';}
bool digit(char c){return c>='0'&&c<='9';}
bool alnum(char c){return letter(c)||digit(c);}
bool segment(std::string_view s){
    if(s.empty()||!letter(s.front())||!alnum(s.back()))return false;
    char prev=0;for(char c:s){if(!alnum(c)&&(c!='-'||prev=='-'))return false;prev=c;}return true;
}
bool reserved(std::string_view s){
    s=s.substr(0,s.find('.'));
    return s=="con"||s=="prn"||s=="aux"||s=="nul"||(s.size()==4&&(s.substr(0,3)=="com"||s.substr(0,3)=="lpt")&&s[3]>='1'&&s[3]<='9');
}
bool suffix(std::string_view s,std::string_view end){return s.size()>=end.size()&&s.substr(s.size()-end.size())==end;}
bool display(const std::string& s){
    if(s.empty()||s.size()>48)return false;
    tw_text t{};t.length=uint16_t(s.size());memcpy(t.bytes,s.data(),s.size());return sdk::valid_text(t);
}
bool abi(std::string_view s){
    if(s.empty()||s.size()>96)return false;
    auto an=[](char c){return alnum(c)||(c>='A'&&c<='Z');};
    if(!an(s.front()))return false;
    for(char c:s)if(!an(c)&&c!='.'&&c!='-'&&c!='_')return false;
    return true;
}
using json::Reader;
using json::nibble;
bool read_sdk(Reader& r,uint16_t& major,uint16_t& minor){
    const char*const keys[]={"major","minor"};
    return r.object(keys,3,[&](unsigned i){uint32_t v;if(!r.number(v,i?0:1,65535))return false;(i?minor:major)=uint16_t(v);return true;});
}
bool read_version(Reader& r,Version& v){std::string s;return r.str(s,17)&&version(s,v);}
bool read_runtime(Reader& r,Runtime& rt){
    std::string s;if(!r.str(s,4))return false;
    if(s=="json")rt=Json;else if(s=="lua")rt=Lua;else if(s=="elf")rt=Elf;else return false;return true;
}
bool read_tool(Reader& r,Tool& t){
    const char*const keys[]={"id","name","runtime","entry","ui","icon","target","abi","permissions","resources","https_origins"};
    uint32_t seen=0;bool image=false;
    bool ok=r.object(keys,7,[&](unsigned i){
        switch(i){
            case 0:return r.str(t.id,48)&&tool_id(t.id);
            case 1:return r.str(t.name,48)&&display(t.name);
            case 2:return read_runtime(r,t.runtime);
            case 3:return r.str(t.entry,192)&&path(t.entry);
            case 4:return r.str(t.ui,192)&&path(t.ui)&&suffix(t.ui,".json");
            case 5:return r.str(t.icon,192)&&path(t.icon);
            case 6:{std::string s;return r.str(s,8)&&s=="esp32s3";}
            case 7:return r.str(t.abi,96)&&abi(t.abi);
            case 8:{
                const char*const perms[]={"power.read","time.read","sensors.read","gps.read","storage.private","network.https","bluetooth.managed","lora.managed","audio.managed","notifications","background","diagnostics.read","maps.open","maps.read","maps.personal.read"};
                const tw_permissions masks[]={TW_PERM_POWER_READ,TW_PERM_TIME_READ,TW_PERM_SENSORS_READ,TW_PERM_GPS_READ,TW_PERM_STORAGE_PRIVATE,TW_PERM_NETWORK_HTTPS,TW_PERM_BLUETOOTH,TW_PERM_LORA,TW_PERM_AUDIO,TW_PERM_NOTIFICATIONS,TW_PERM_BACKGROUND,TW_PERM_DIAGNOSTICS,TW_PERM_MAPS_OPEN,TW_PERM_MAPS_READ,TW_PERM_MAPS_PERSONAL_READ};
                return r.array(0,15,[&]{std::string s;if(!r.str(s,32))return false;for(unsigned k=0;k<sizeof(perms)/sizeof(perms[0]);++k)if(s==perms[k]){if(t.requested&masks[k])return false;t.requested|=masks[k];return true;}return false;});
            }
            case 10:return r.array(1,4,[&]{
                std::string origin;sdk::Authority a{};
                if(!r.str(origin,128)||!sdk::https_origin(origin,a)||
                   std::find(t.https_origins.begin(),t.https_origins.end(),origin)!=t.https_origins.end())return false;
                t.https_origins.push_back(std::move(origin));return true;
            });
            case 9:{
                const char*const resource[]={"heap_kib","image_kib"};
                return r.object(resource,0,[&](unsigned k){uint32_t v;if(!r.number(v,k?1:32,k?256:512))return false;if(k){t.image_kib=uint16_t(v);image=true;}else t.heap_kib=uint16_t(v);return true;});
            }
        }return false;
    },&seen);
    if(!ok||(!t.https_origins.empty()&&!(t.requested&TW_PERM_NETWORK_HTTPS)))return false;
    if(t.runtime==Json)return (seen&(8|64|128))==0&&!t.ui.empty()&&!image;
    if(t.runtime==Lua)return (seen&(64|128))==0&&suffix(t.entry,".lua")&&!t.ui.empty()&&!image;
    if(!suffix(t.entry,".elf")||(seen&(64|128))!=(64|128))return false;
    if(!image)t.image_kib=256;
    return true;
}
bool read_remote(Reader& r,Remote& e){
    const char*const keys[]={"id","name","version","sdk","runtimes","artifact","bytes","sha256","target","abi"};
    uint32_t seen=0;
    bool ok=r.object(keys,255,[&](unsigned i){
        switch(i){
            case 0:return r.str(e.id,96)&&package_id(e.id);
            case 1:return r.str(e.name,48)&&display(e.name);
            case 2:return read_version(r,e.ver);
            case 3:return read_sdk(r,e.major,e.minor);
            case 4:return r.array(1,3,[&]{Runtime rt;if(!read_runtime(r,rt)||(e.runtimes&rt))return false;e.runtimes|=rt;return true;});
            case 5:return r.str(e.url,512)&&https_url(e.url);
            case 6:return r.number(e.bytes,1,max_archive);
            case 7:{std::string s;return r.str(s,64)&&digest_from_hex(s,e.sha);}
            case 8:{std::string s;return r.str(s,8)&&s=="esp32s3";}
            case 9:return r.str(e.abi,96)&&abi(e.abi);
        }return false;
    },&seen);
    return ok&&((seen&768)==((e.runtimes&Elf)?768u:0u));
}
uint16_t le16(const uint8_t* p){return uint16_t(p[0])|uint16_t(p[1])<<8;}
uint32_t le32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
Result frame(const Bytes& b,const char* magic,size_t max,const Crypto& c,std::string_view& payload){
    if(b.size()<10||b.size()>max||memcmp(b.data(),magic,4))return Result::Invalid;
    size_t n=le32(b.data()+4);if(n>b.size()-10)return Result::Invalid;
    size_t sig=le16(b.data()+8+n);
    if(sig<8||sig>80||b.size()!=10+n+sig)return Result::Invalid;
    if(!c.verify(b.data(),8+n,b.data()+10+n,sig))return Result::Untrusted;
    payload={reinterpret_cast<const char*>(b.data()+8),n};return Result::Ok;
}
}
const char* message(Result r){
    switch(r){case Result::Ok:return "Done";case Result::Invalid:return "Invalid package or catalog";case Result::Untrusted:return "Signature or trust check failed";case Result::Incompatible:return "Incompatible SDK / runtime ABI";case Result::Conflict:return "Version or repository conflict";case Result::Rollback:return "Older version / replay rejected";case Result::NotFound:return "Not found";case Result::Busy:return "Busy; retry after stop";case Result::Limit:return "Storage or resource limit";case Result::Io:return "Storage / download failed";case Result::Unavailable:return "Unavailable";case Result::Cancelled:return "Cancelled";case Result::InternetBlocked:return "Destination blocked by Internet policy";case Result::Authentication:return "Release authentication failed; check Vault token and grant";}return "Unknown";
}
bool Version::operator==(const Version& v)const{return major==v.major&&minor==v.minor&&patch==v.patch;}
bool Version::operator<(const Version& v)const{if(major!=v.major)return major<v.major;if(minor!=v.minor)return minor<v.minor;return patch<v.patch;}
std::string Version::str()const{return std::to_string(major)+"."+std::to_string(minor)+"."+std::to_string(patch);}
bool version(std::string_view s,Version& v){
    uint16_t parts[3]{};for(unsigned i=0;i<3;++i){auto d=s.find('.');auto t=s.substr(0,d);if(t.empty()||t.size()>5||(t.size()>1&&t.front()=='0')||(i<2)==(d==s.npos))return false;
        unsigned n=0;for(char c:t){if(!digit(c))return false;n=n*10+unsigned(c-'0');}if(n>65535)return false;parts[i]=uint16_t(n);if(d!=s.npos)s.remove_prefix(d+1);}
    v={parts[0],parts[1],parts[2]};return true;
}
bool package_id(std::string_view s){if(s.size()>96||s.find('.')==s.npos||reserved(s))return false;while(true){auto d=s.find('.');if(!segment(s.substr(0,d)))return false;if(d==s.npos)return true;s.remove_prefix(d+1);}}
bool tool_id(std::string_view s){return s.size()<=48&&segment(s)&&!reserved(s);}
bool path(std::string_view s){
    if(s.empty()||s.size()>192)return false;
    while(true){auto d=s.find('/');auto p=s.substr(0,d);if(p.empty()||p.size()>64||!alnum(p.front())||p.back()=='.'||reserved(p))return false;for(char c:p)if(!alnum(c)&&c!='.'&&c!='-'&&c!='_')return false;if(d==s.npos)return true;s.remove_prefix(d+1);}
}
bool tool_reference(std::string_view s){if(s.substr(0,6)!="addon:")return false;s.remove_prefix(6);auto d=s.find('/');return d!=s.npos&&package_id(s.substr(0,d))&&tool_id(s.substr(d+1));}
bool https_url(std::string_view s){sdk::Authority a{};return sdk::https_authority(s,a);}
bool digest_from_hex(std::string_view s,Digest& d){if(s.size()!=64)return false;for(unsigned i=0;i<32;++i){int a=nibble(s[2*i]),b=nibble(s[2*i+1]);if(a<0||b<0)return false;d[i]=uint8_t(a*16+b);}return true;}
std::string hex(const Digest& d){const char* h="0123456789abcdef";std::string s;for(auto v:d){s+=h[v>>4];s+=h[v&15];}return s;}
bool compatible(const Remote& e,const Compatibility& c){return e.major==c.major&&e.minor<=c.minor&&(!(e.runtimes&Elf)||(!c.elf_abi.empty()&&e.abi==c.elf_abi));}
bool compatible(const Manifest& m,const Compatibility& c){if(m.major!=c.major||m.minor>c.minor)return false;for(auto&t:m.tools)if(t.runtime==Elf&&(c.elf_abi.empty()||t.abi!=c.elf_abi))return false;return true;}
bool matches(const Manifest& m,const Remote& e){if(m.id!=e.id||m.name!=e.name||!(m.ver==e.ver)||m.major!=e.major||m.minor!=e.minor)return false;unsigned mask=0;for(auto&t:m.tools){mask|=t.runtime;if(t.runtime==Elf&&t.abi!=e.abi)return false;}return mask==e.runtimes;}
const FileView* Package::find(std::string_view p)const{for(auto& f:files)if(f.path==p)return &f;return nullptr;}
Result parse_manifest(std::string_view s,Manifest& out){
    if(s.empty()||s.size()>max_manifest)return Result::Invalid;
    Manifest m;Reader r(s);const char*const keys[]={"manifest_version","id","name","version","sdk","tools"};
    if(!r.object(keys,63,[&](unsigned i){
        switch(i){
            case 0:{uint32_t n;return r.number(n,1,1);}
            case 1:return r.str(m.id,96)&&package_id(m.id);
            case 2:return r.str(m.name,48)&&display(m.name);
            case 3:return read_version(r,m.ver);
            case 4:return read_sdk(r,m.major,m.minor);
            case 5:return r.array(1,max_tools,[&]{Tool t;if(!read_tool(r,t))return false;for(auto& old:m.tools)if(old.id==t.id)return false;m.tools.push_back(std::move(t));return true;});
        }return false;
    })||!r.done())return Result::Invalid;
    for(const auto& t:m.tools){if(!t.https_origins.empty()&&(m.major!=1||m.minor<4))return Result::Invalid;if((t.requested&(TW_PERM_MAPS_OPEN|TW_PERM_MAPS_READ|TW_PERM_MAPS_PERSONAL_READ))&&(m.major!=1||m.minor<5))return Result::Invalid;}
    out=std::move(m);return Result::Ok;
}
Result verify_catalog(const Bytes& b,const Crypto& c,Catalog& out){
    std::string_view s;auto rc=frame(b,"TWC1",max_catalog,c,s);if(rc!=Result::Ok)return rc;
    Catalog cat;Reader r(s);const char*const keys[]={"catalog_version","repository_id","release","sequence","packages"};
    if(!r.object(keys,31,[&](unsigned i){
        switch(i){
            case 0:{uint32_t n;return r.number(n,1,1);}
            case 1:return r.str(cat.id,96)&&package_id(cat.id);
            case 2:return read_version(r,cat.release);
            case 3:return r.number(cat.sequence,1,UINT32_MAX);
            case 4:return r.array(0,max_remote,[&]{Remote e;if(!read_remote(r,e))return false;for(auto& old:cat.packages)if(old.id==e.id)return false;cat.packages.push_back(std::move(e));return true;});
        }return false;
    })||!r.done())return Result::Invalid;
    // Content, not ECDSA randomness, identifies repeated signed catalog versions.
    if(!c.hash(reinterpret_cast<const uint8_t*>(s.data()),s.size(),cat.signed_digest))return Result::Untrusted;
    out=std::move(cat);return Result::Ok;
}
Result verify_package(const Bytes& b,const Crypto& c,Package& out){
    std::string_view payload;auto rc=frame(b,"TWP1",max_archive,c,payload);if(rc!=Result::Ok)return rc;
    auto* p=reinterpret_cast<const uint8_t*>(payload.data());size_t n=payload.size(),i=0;
    if(n<2)return Result::Invalid;
    unsigned count=le16(p);i=2;if(!count||count>max_files)return Result::Invalid;
    Package pkg;
    for(unsigned k=0;k<count;++k){
        if(n-i<6)return Result::Invalid;
        size_t len=le16(p+i),size=le32(p+i+2);i+=6;
        if(!len||len>n-i||size>n-i-len)return Result::Invalid;
        std::string_view name(reinterpret_cast<const char*>(p+i),len);i+=len;
        if(!path(name))return Result::Invalid;
        for(auto& f:pkg.files)if(name==f.path||
            (name.size()>f.path.size()&&name.substr(0,f.path.size())==f.path&&name[f.path.size()]=='/')||
            (f.path.size()>name.size()&&f.path.substr(0,name.size())==name&&f.path[name.size()]=='/'))return Result::Invalid;
        pkg.files.push_back({name,p+i,size});i+=size;
    }
    if(i!=n)return Result::Invalid;
    auto* mf=pkg.find("manifest.json");if(!mf)return Result::Invalid;
    if(parse_manifest({reinterpret_cast<const char*>(mf->data),mf->size},pkg.manifest)!=Result::Ok)return Result::Invalid;
    for(auto& t:pkg.manifest.tools)for(auto* ref:{&t.entry,&t.ui,&t.icon})if(!ref->empty()){auto* f=pkg.find(*ref);if(!f||!f->size)return Result::Invalid;}
    out=std::move(pkg);return Result::Ok;
}
}
