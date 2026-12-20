#include "secure_storage.h"
#include "storage_manager.h"
#include "tool_policy.h"
#include "car_history.h"
#include "data_format.h"
#include <SD.h>
#include <Preferences.h>
#include "flash_preferences.h"
#include <mutex>
#include <atomic>
#include <cstring>

namespace secure_storage {
namespace {
using vault::Result;
struct Spec {const char* label;const char* path;const char* pref;ToolId caller;size_t limit;};
constexpr Spec specs[]={
    {"GPS waypoints","/gps_waypoints.csv","waypoints",ToolId::Waypoints,8192},
    {"NFC before capture","/nfc_before.txt","nfc_before",ToolId::NfcReader,8192},
    {"NFC after capture","/nfc_after.txt","nfc_after",ToolId::NfcReader,8192},
    {"NFC saved profiles","FFat:nfc_profiles","nfc_profiles",ToolId::NfcSaved,3999},
    {"Car location history","/maps/mapsdata/car_location_history","car_history",ToolId::Car,4096},
    {"GPS receiver backup","/GPS/receiver-a.dbd","gps_dbd",ToolId::Gps,0}
};
const Spec* spec(Dataset d){auto i=unsigned(d);return i<unsigned(Dataset::Count)?&specs[i]:nullptr;}
std::mutex lock;
std::atomic<uint32_t> dbd_revision{0};
struct Policy {char id[33]{};bool sealed=false;};
bool valid_id(const char* id){if(!id||strlen(id)!=32)return false;for(;*id;++id)if(!((*id>='0'&&*id<='9')||(*id>='a'&&*id<='f')))return false;return true;}
bool policy(const Spec& s,Policy& p){
    // An absent namespace is the normal unconfigured state. Create the
    // namespace before reading so that actual NVS failures are not ignored.
    Preferences kv;if(!kv.begin("secure_data",false))return false;
    bool ok=true;
    if(kv.isKey(s.pref)){auto n=kv.getBytesLength(s.pref);char v[34]{};
        ok=n==sizeof(v)&&kv.getBytes(s.pref,v,sizeof(v))==sizeof(v)&&v[33]==0&&(v[0]=='0'||v[0]=='1')&&valid_id(v+1);
        if(ok){p.sealed=v[0]=='1';memcpy(p.id,v+1,33);}
    }
    kv.end();return ok;
}
bool persist(const Spec& s,const Policy& p){
    Preferences kv;if(!kv.begin("secure_data",false))return false;
    char v[34]{};v[0]=p.sealed?'1':'0';memcpy(v+1,p.id,33);
    bool ok=p.id[0]?kv.putBytes(s.pref,v,sizeof(v))==sizeof(v):(!kv.isKey(s.pref)||kv.remove(s.pref));kv.end();return ok;
}
// Receiver backups can outlive their write policy (including on a removed
// card). Keep a compact, conservative set of previous key IDs in internal
// flash. Never release one merely because the current SD card is empty.
struct HistoricalKeys {char ids[vault::max_records][vault::id_size]{};};
constexpr uint32_t historical_magic=0x324b4244;
struct CompactKeys {uint32_t magic=historical_magic,count=0;uint8_t ids[vault::max_records][16]{};};
uint8_t hex_digit(char c){return uint8_t(c<='9'?c-'0':c-'a'+10);}
bool historical(Preferences& kv,HistoricalKeys& h){
    if(!kv.isKey("dbd_keys"))return true;
    const size_t bytes=kv.getBytesLength("dbd_keys");
    if(bytes==sizeof(h)){
        if(kv.getBytes("dbd_keys",&h,sizeof(h))!=sizeof(h))return false;
        for(auto& id:h.ids)if(id[0]&&(!memchr(id,0,sizeof(id))||!valid_id(id)))return false;
        return true;
    }
    CompactKeys compact;if(bytes<8||bytes>sizeof(compact)||kv.getBytes("dbd_keys",&compact,bytes)!=bytes||compact.magic!=historical_magic||compact.count>vault::max_records||bytes!=8+16*compact.count)return false;
    constexpr char hex[]="0123456789abcdef";
    for(unsigned i=0;i<compact.count;++i){for(unsigned j=0;j<16;++j){h.ids[i][j*2]=hex[compact.ids[i][j]>>4];h.ids[i][j*2+1]=hex[compact.ids[i][j]&15];}h.ids[i][32]=0;}
    return true;
}
bool store_historical(Preferences& kv,const HistoricalKeys& h){
    CompactKeys compact;for(auto& id:h.ids)if(id[0]){auto* out=compact.ids[compact.count++];for(unsigned j=0;j<16;++j)out[j]=uint8_t(hex_digit(id[j*2])<<4|hex_digit(id[j*2+1]));}
    const size_t bytes=8+16*compact.count;return kv.putBytes("dbd_keys",&compact,bytes)==bytes;
}
bool retain_database_key(const char* id){
    if(!id[0])return true;Preferences kv;if(!kv.begin("secure_data",false))return false;
    HistoricalKeys h;if(!historical(kv,h)){kv.end();return false;}
    char* empty=nullptr;for(auto& item:h.ids){if(!strcmp(item,id)){if(kv.getBytesLength("dbd_keys")==sizeof(h))store_historical(kv,h);kv.end();return true;}if(!item[0]&&!empty)empty=item;}
    if(!empty){kv.end();return false;}strcpy(empty,id);bool ok=store_historical(kv,h);kv.end();return ok;
}
bool current(uint32_t gen){auto v=storage_stats();return v.media&&!v.usb_owned&&v.media_generation==gen;}
bool authorized(const Spec& s){return tool_policy_enabled(tool_catalog_entry(unsigned(s.caller))->reference);}
struct Source {const uint8_t* p;size_t left;};
bool memory_read(void* v,uint8_t* p,size_t n){auto& s=*static_cast<Source*>(v);if(n>s.left)return false;if(n){memcpy(p,s.p,n);s.p+=n;s.left-=n;}return true;}
bool file_read(void* v,uint8_t* p,size_t n){return static_cast<File*>(v)->read(p,n)==n;}
bool file_write(void* v,const uint8_t* p,size_t n){return static_cast<File*>(v)->write(p,n)==n;}
struct Output {std::string& data;size_t limit;};
bool memory_write(void* v,const uint8_t* p,size_t n){auto& o=*static_cast<Output*>(v);if(n>o.limit-o.data.size())return false;o.data.append(reinterpret_cast<const char*>(p),n);return true;}
void wipe(std::string& s){if(!s.empty())encryption::clear(&s[0],s.size());s.clear();}
enum class Format { Missing, Plain, Protected, Invalid, Io };
Format probe_file(File& f,char id[33]){
    if(!f)return Format::Io;
#ifndef TWATCH_SIMULATOR
    if(f.isDirectory())return Format::Io;
#endif
    uint8_t h[encryption::vault_header_bytes]{};size_t len=f.size()<sizeof(h)?f.size():sizeof(h);
    if(len&&f.read(h,len)!=len)return Format::Io;
    if(!f.seek(0))return Format::Io;
    // Cheap storage dispatch: no KDF, authentication, Vault lookup, or crypto
    // working buffers for the normal plaintext branch.
    if(len<5||memcmp(h,"TWENC",5))return Format::Plain;
    uint8_t binary[16];if(!encryption::vault_key_id(h,len,binary))return Format::Invalid;
    constexpr char hex[]="0123456789abcdef";for(unsigned i=0;i<16;++i){id[2*i]=hex[binary[i]>>4];id[2*i+1]=hex[binary[i]&15];}id[32]=0;
    return Format::Protected;
}
Format probe(const Spec& s,char id[33]){
    if(!SD.exists(s.path))return Format::Missing;
    auto f=SD.open(s.path,FILE_READ);auto rc=probe_file(f,id);f.close();return rc;
}
// Profiles use internal FFat; legacy NVS keys are read-only migration sources.
// Vault key resolution and authenticated encryption remain unchanged.
constexpr char profile_ns[]="nfc_profiles",plain_key[]="profiles",cipher_key[]="protected";
bool profile_cipher(FlashPreferences& p,std::string& data){
    size_t n=p.getBytesLength(cipher_key);
    if(n<encryption::vault_header_bytes+encryption::tag_bytes||n>encryption::vault_encrypted_size(3999))return false;
    data.resize(n);return p.getBytes(cipher_key,&data[0],n)==n;
}
bool id_from(const std::string& cipher,char id[33]){
    uint8_t binary[16];if(!encryption::vault_key_id(reinterpret_cast<const uint8_t*>(cipher.data()),cipher.size(),binary))return false;
    const char* hex="0123456789abcdef";for(unsigned i=0;i<16;++i){id[2*i]=hex[binary[i]>>4];id[2*i+1]=hex[binary[i]&15];}id[32]=0;return true;
}
Result decrypt_profiles(ToolId caller,const std::string& cipher,const char* id,std::string& out){
    Source src{reinterpret_cast<const uint8_t*>(cipher.data()),cipher.size()};Output dst{out,3999};
    auto rc=vault::crypt_stream(caller,id,false,cipher.size(),memory_read,&src,memory_write,&dst);
    if(rc!=Result::Ok)wipe(out);return rc;
}
Format profile_probe(char id[33]){
    FlashPreferences kv;if(!kv.begin(profile_ns,false))return Format::Io;
    if(!kv.isKey(cipher_key)){bool plain=kv.isKey(plain_key);bool healthy=kv.good();kv.end();return !healthy?Format::Io:plain?Format::Plain:Format::Missing;}
    std::string cipher;bool ok=profile_cipher(kv,cipher)&&id_from(cipher,id);kv.end();return ok?Format::Protected:Format::Invalid;
}

}
const char* label(Dataset d){auto* s=spec(d);return s?s->label:"Unknown";}
const char* path(Dataset d){auto* s=spec(d);return s?s->path:"";}
bool protection_info(Dataset d,ProtectionInfo& out){
    out={};auto* s=spec(d);Policy p;if(!s||!policy(*s,p))return false;
    memcpy(out.key,p.id,sizeof(out.key));
    out.available=true;out.sealed=p.sealed;
    // This is policy metadata, not an authenticated inspection of all files.
    out.status=d==Dataset::GpsDatabase?"Not verified":p.sealed?"Previously protected (not verified)":p.id[0]?"Pending encrypted save":"Not verified";
    return true;
}
const char* policy_status(Dataset d){ProtectionInfo info;protection_info(d,info);return info.status;}
void inspect_protection_data(Dataset d,ProtectionInfo& info){
    if(!info.available)return;
    if(d!=Dataset::GpsDatabase){info.data_status="Not checked (multiple stores)";return;}
    StorageAccess access;if(!access){info.data_status="SD unavailable";return;}
    auto gen=storage_stats().media_generation;bool plain=false,cipher=false,unknown=false;
    for(auto path:{"/GPS/receiver-a.dbd","/GPS/receiver-b.dbd","/GPS/receiver.part"}){
        if(!SD.exists(path))continue;auto f=SD.open(path,FILE_READ);char id[33]{};auto format=probe_file(f,id);
        if(format==Format::Protected)cipher=true;
        else if(format==Format::Plain){char magic[4]{};if(f.read(reinterpret_cast<uint8_t*>(magic),sizeof(magic))!=sizeof(magic)||memcmp(magic,"GDP1",4))unknown=true;else plain=true;}
        else unknown=true;f.close();
    }
    info.data_status=!current(gen)||unknown?"Unknown / unverified":plain&&cipher?"Mixed formats (unverified)":cipher?"Encrypted format (unverified)":plain?"Plain format (unverified)":"No backup files";
}
const ToolEntry* protection_tool(Dataset d){const auto* s=spec(d);return s?tool_catalog_entry(unsigned(s->caller)):nullptr;}
uint32_t gps_database_revision(){return dbd_revision.load();}
bool gps_database_key(char (&id)[33]){
    Policy p;id[0]=0;
    if(!policy(*spec(Dataset::GpsDatabase),p)||!p.id[0])return false;
    memcpy(id,p.id,sizeof(id));return true;
}
bool gps_database_policy(GpsDatabasePolicy& out){
    out={};out.revision=dbd_revision.load();Policy p;
    if(!policy(*spec(Dataset::GpsDatabase),p)||out.revision!=dbd_revision.load())return false;
    memcpy(out.key,p.id,sizeof(out.key));
    if(out.encrypted()){out.epoch=vault::session_epoch();out.grant=vault::grant_revision();}
    out.loaded=true;return true;
}
bool gps_database_current(const GpsDatabasePolicy& p){
    return p.loaded&&p.revision==dbd_revision.load()&&(!p.encrypted()||
        (p.epoch==vault::session_epoch()&&p.grant==vault::grant_revision()&&vault::state()!=vault::State::Locked));
}
namespace {
bool gps_slot(const char* path){return path&&(!strcmp(path,"/GPS/receiver-a.dbd")||!strcmp(path,"/GPS/receiver-b.dbd")||!strcmp(path,"/GPS/receiver.part"));}
// Plain snapshots carry a checksum over the entire database, including its
// identity and age metadata. This detects accidental corruption, not forgery.
struct PlainDatabase {uint32_t magic=0x31504447u,bytes=0,checksum=0;}; // GDP1
uint32_t database_checksum(const void* data,size_t size){
    uint32_t h=2166136261u;auto* p=static_cast<const uint8_t*>(data);
    while(size--){h^=*p++;h*=16777619u;}return h;
}
struct DatabaseOutput {uint8_t* p;size_t cap,used=0;};
bool database_output(void* v,const uint8_t* data,size_t n){
    auto& o=*static_cast<DatabaseOutput*>(v);if(n>o.cap-o.used)return false;
    memcpy(o.p+o.used,data,n);o.used+=n;return true;
}
}
GpsDatabaseRead gps_database_read(const GpsDatabasePolicy& p,const char* path,void* data,size_t cap,size_t& used){
    using R=GpsDatabaseRead;used=0;
    if(!gps_slot(path)||!data||!cap||cap>gps_database_limit)return R::Invalid;
    if(!gps_database_current(p)||!authorized(*spec(Dataset::GpsDatabase)))return R::Unavailable;
    auto f=SD.open(path,FILE_READ);if(!f)return storage_path_missing(path)?R::Missing:R::Unavailable;
    char id[33]{};auto format=probe_file(f,id);const auto size=f.size();
    if(format==Format::Io)return R::Unavailable;
    if(format==Format::Invalid)return R::Invalid;
    if(format==Format::Protected){
        if(!p.encrypted()||strcmp(id,p.key))return R::OtherPolicy;
        if(size>encryption::vault_encrypted_size(cap))return R::Invalid;
        DatabaseOutput out{static_cast<uint8_t*>(data),cap};
        auto rc=vault::crypt_stream(ToolId::Gps,p.key,false,size,file_read,&f,database_output,&out);
        if(!gps_database_current(p))return R::Unavailable;
        if(rc!=Result::Ok)return rc==Result::Authentication||rc==Result::Invalid?R::Invalid:R::Unavailable;
        used=out.used;return R::Good;
    }
    PlainDatabase h;
    if(size<sizeof(h))return R::Invalid;
    if(f.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))!=sizeof(h))return R::Unavailable;
    if(h.magic!=PlainDatabase{}.magic||!h.bytes||h.bytes>cap||size!=sizeof(h)+h.bytes)return R::Invalid;
    if(p.encrypted())return R::OtherPolicy;
    if(f.read(static_cast<uint8_t*>(data),h.bytes)!=h.bytes)return R::Unavailable;
    if(database_checksum(data,h.bytes)!=h.checksum)return R::Invalid;
    if(!gps_database_current(p))return R::Unavailable;
    used=h.bytes;return R::Good;
}
vault::Result gps_database_write(const GpsDatabasePolicy& p,const char* path,const void* data,size_t size){
    if(!gps_slot(path)||!data||!size||size>gps_database_limit)return Result::Invalid;
    if(!gps_database_current(p)||!authorized(*spec(Dataset::GpsDatabase)))return Result::Denied;
    if(SD.exists(path))return Result::Exists;
    auto f=SD.open(path,FILE_WRITE);if(!f)return Result::Io;
    Result rc=Result::Io;
    if(p.encrypted()){
        Source src{static_cast<const uint8_t*>(data),size};
        rc=vault::crypt_stream(ToolId::Gps,p.key,true,size,memory_read,&src,file_write,&f);
    }else{
        PlainDatabase h;h.bytes=uint32_t(size);h.checksum=database_checksum(data,size);
        if(f.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h)&&
           f.write(static_cast<const uint8_t*>(data),size)==size)rc=Result::Ok;
    }
    f.flush();f.close();return gps_database_current(p)?rc:Result::Denied;
}
bool key_in_use(const char* id){
    // Called within Vault's own guard: do not take the storage mutex here
    // (storage -> Vault is the only supported lock order).
    for(const auto& s:specs){Policy p;if(!policy(s,p)||!strcmp(p.id,id))return true;}
    Preferences kv;if(!kv.begin("secure_data",false))return true;HistoricalKeys h;bool ok=historical(kv,h);kv.end();if(!ok)return true;
    for(auto& item:h.ids)if(!strcmp(item,id))return true;
    return false;
}
// A shared sealed policy must never strand existing plaintext group files.
// Until a group-wide rekey operation exists, configure protection before creating groups.
static bool has_group_files(const char* root){
    bool any=false;
    bool ok=storage_visit_directory(root,[](const char*,bool,void* context){*static_cast<bool*>(context)=true;return false;},&any);
    return any||(!ok&&SD.exists(root)); // unknown is not empty
}
static bool has_nfc_exports(bool profiles){
    bool any=false;
    auto visit=[&](const char* name,bool dir){
        if(dir||!name)return true;
        size_t n=strlen(name);
        auto suffix=[&](const char* ext){size_t z=strlen(ext);if(n<=z)return false;
            for(size_t i=0;i<z;++i){char c=name[n-z+i];if(c>='A'&&c<='Z')c+=('a'-'A');if(c!=ext[i])return false;}return true;};
        for(const char* journal:{".secure-old",".secure-part"})if(suffix(journal)){n-=strlen(journal);break;}
        any=profiles?(suffix(".ndef")||suffix(".nfc")):suffix(".diff");
        return !any;
    };
    bool ok=storage_visit_directory("/nfc/exports",[](const char* n,bool d,void* ctx){return (*static_cast<decltype(visit)*>(ctx))(n,d);},&visit);
    return any||(!ok&&SD.exists("/nfc/exports"));
}
Result configure(Dataset d,const char* key){
    auto* s=spec(d);if(!s||!key||(*key&&!valid_id(key)))return Result::Invalid;
    std::lock_guard<std::mutex> guard(lock);
    if(vault::state()!=vault::State::Unlocked)return Result::Locked;
    auto e=vault::session_epoch();
    // GPS write-policy changes do not inspect/convert the card. Previous keys
    // are retained conservatively, so this policy can be configured offline.
    StorageAccess access(d!=Dataset::GpsDatabase);if(d!=Dataset::GpsDatabase&&!access)return Result::Io;
    Policy p;if(!policy(*s,p))return Result::Io;
    if(d==Dataset::Waypoints&&strcmp(p.id,key)&&has_group_files("/maps/mapsdata/Waypoints"))return Result::Denied;
    if(d==Dataset::CarHistory&&strcmp(p.id,key)&&has_group_files(maps::car_history_root))return Result::Denied;
    if(strcmp(p.id,key)&&((d==Dataset::NfcProfiles&&(has_group_files("/nfc/profiles")||has_nfc_exports(true)))||
       (d==Dataset::NfcBefore&&has_group_files("/nfc/snapshots/before"))||
       (d==Dataset::NfcAfter&&(has_group_files("/nfc/snapshots/after")||has_nfc_exports(false)))))return Result::Denied;
    char id[33]{};auto f=(d==Dataset::CarHistory||d==Dataset::GpsDatabase)?Format::Missing:d==Dataset::NfcProfiles?profile_probe(id):probe(*s,id);
    if(f==Format::Invalid||f==Format::Io)return Result::Invalid;
    if((p.sealed&&strcmp(p.id,key))||(f==Format::Protected&&strcmp(id,key)))return Result::Denied;
    if(*key){vault::Record r{};auto rc=vault::read_user(key,r);bool valid=r.kind==vault::Kind::Key;encryption::clear(&r,sizeof(r));if(rc!=Result::Ok)return rc;if(!valid)return Result::Invalid;}
    if(vault::state()!=vault::State::Unlocked||vault::session_epoch()!=e)return Result::Locked;
    if(d==Dataset::GpsDatabase&&strcmp(p.id,key)&&!retain_database_key(p.id))return Result::Io;
    strcpy(p.id,key);p.sealed=p.sealed||f==Format::Protected;
    if(!persist(*s,p))return Result::Io;
    if(d==Dataset::GpsDatabase)++dbd_revision;
    return Result::Ok;
}
static Result read_file(const Spec* s,std::string& out,bool group=false,data_format::Type expected=data_format::Type::Unknown,bool require_policy=false){
    wipe(out);if(!s||!authorized(*s))return Result::Denied;
    std::lock_guard<std::mutex> guard(lock);StorageAccess access;if(!access)return Result::Io;
    const auto gen=storage_stats().media_generation;Policy p;if(!policy(*s,p))return Result::Io;
    char id[33]{};std::string old,part;bool recover=false;
    if(group){old=std::string(s->path)+".secure-old";part=std::string(s->path)+".secure-part";recover=!SD.exists(s->path)&&SD.exists(old.c_str());}
    const char* source=recover?old.c_str():s->path;auto f=SD.open(source,FILE_READ);auto format=f?probe_file(f,id):SD.exists(source)?Format::Io:Format::Missing;
    if(format==Format::Missing)return p.sealed&&!group?Result::Authentication:Result::Missing;
    if(format==Format::Invalid||(p.sealed&&format!=Format::Protected&&!(group&&format==Format::Missing)))return Result::Authentication;
    if(format==Format::Io)return Result::Io;
    if(format==Format::Protected&&((require_policy&&!p.id[0])||(p.id[0]&&strcmp(id,p.id))))return Result::Authentication;
    Result rc=Result::Io;
    if(format==Format::Plain){
        if(f.size()<=s->limit){out.resize(f.size());rc=(!out.size()||f.read(reinterpret_cast<uint8_t*>(&out[0]),out.size())==out.size())?Result::Ok:Result::Io;}
        else rc=Result::Limit;
    }else if(f.size()<=encryption::vault_encrypted_size(s->limit)){
        Output dst{out,s->limit};rc=vault::crypt_stream(s->caller,id,false,f.size(),file_read,&f,memory_write,&dst);
        if(rc==Result::Missing)rc=Result::Denied;
    }else rc=Result::Limit;
    f.close();if(!current(gen))rc=Result::Io;
    if(rc==Result::Ok&&expected!=data_format::Type::Unknown&&data_format::identify(out.data(),out.size())!=expected)rc=Result::Invalid;
    // Recover only a readable committed version, never promote an unverified partial write.
    if(group&&rc==Result::Ok){if(recover&&!SD.rename(old.c_str(),s->path))rc=Result::Io;
        if(rc==Result::Ok){if(SD.exists(old.c_str()))SD.remove(old.c_str());if(SD.exists(part.c_str()))SD.remove(part.c_str());}}
    if(rc!=Result::Ok)wipe(out);return rc;
}
static Result write_file(const Spec* s,const void* data,size_t size,bool group=false,int replacement=0){
    if(!s||!authorized(*s))return Result::Denied;
    if(size>s->limit||(size&&!data))return Result::Invalid;
    std::lock_guard<std::mutex> guard(lock);StorageAccess access;if(!access)return Result::Io;
    const auto gen=storage_stats().media_generation;Policy p;if(!policy(*s,p))return Result::Io;
    char id[33]{};auto format=probe(*s,id);
    if(replacement==1&&format!=Format::Missing)return Result::Exists;
    if(replacement==2&&format==Format::Missing)return Result::Missing;
    if(format==Format::Invalid||format==Format::Io||(p.sealed&&format!=Format::Protected&&!(group&&format==Format::Missing)))return Result::Authentication;
    if(format==Format::Protected&&p.id[0]&&strcmp(p.id,id))return Result::Authentication;
    if(format!=Format::Protected)strcpy(id,p.id);
    // Never overwrite an encrypted file without proving access to its current
    // contents. No silent downgrade and no plaintext temporary file.
    if(format==Format::Protected){
        auto f=SD.open(s->path,FILE_READ);if(!f)return Result::Io;
        auto discard=[](void*,const uint8_t*,size_t){return true;};
        auto rc=vault::crypt_stream(s->caller,id,false,f.size(),file_read,&f,discard,nullptr);f.close();if(rc!=Result::Ok)return rc;
    }
    const std::string temp=std::string(s->path)+".secure-part",old=std::string(s->path)+".secure-old";
    if(SD.exists(temp.c_str())||SD.exists(old.c_str()))return Result::Exists;
    auto f=SD.open(temp.c_str(),FILE_WRITE);if(!f)return Result::Io;
    auto epoch=vault::session_epoch();Result rc=Result::Io;
    if(id[0]){Source src{static_cast<const uint8_t*>(data),size};rc=vault::crypt_stream(s->caller,id,true,size,memory_read,&src,file_write,&f);}
    else rc=(!size||f.write(static_cast<const uint8_t*>(data),size)==size)?Result::Ok:Result::Io;
    f.flush();f.close();
    if(rc==Result::Ok){
        auto check=SD.open(temp.c_str(),FILE_READ);
        const uint64_t expected=id[0]?encryption::vault_encrypted_size(size):size;
        if(!check||check.size()!=expected)rc=Result::Io;check.close();
    }
    if(!current(gen)||(id[0]&&epoch!=vault::session_epoch()))rc=Result::Io;
    if(rc!=Result::Ok){if(current(gen))SD.remove(temp.c_str());return rc;}
    // Publish only after complete write. FAT is not journaled: interrupted
    // replacements leave recovery files instead of silently reverting.
    bool had=format!=Format::Missing;
    Policy prior=p;
    if(id[0]){strcpy(p.id,id);p.sealed=true;if(!persist(*s,p)){SD.remove(temp.c_str());return Result::Io;}}
    if(had&&!SD.rename(s->path,old.c_str())){if(id[0])persist(*s,prior);SD.remove(temp.c_str());return Result::Io;}
    if(!SD.rename(temp.c_str(),s->path)){bool restored=!had||SD.rename(old.c_str(),s->path);if(restored&&id[0])persist(*s,prior);SD.remove(temp.c_str());return Result::Io;}
    if(had&&!SD.remove(old.c_str()))return Result::Io;
    return Result::Ok;
}
Result read(Dataset d,std::string& out){
    if(d==Dataset::CarHistory||d==Dataset::GpsDatabase)return Result::Invalid;
    if(d==Dataset::NfcProfiles)return read_profiles(ToolId::NfcSaved,out);
    return read_file(spec(d),out,d==Dataset::NfcBefore||d==Dataset::NfcAfter);
}
Result write(Dataset d,const void* data,size_t size){
    if(d==Dataset::CarHistory||d==Dataset::GpsDatabase)return Result::Invalid;
    if(d==Dataset::NfcProfiles){if(!data||size>3999)return Result::Invalid;return write_profiles(std::string(static_cast<const char*>(data),size));}
    return write_file(spec(d),data,size,d==Dataset::NfcBefore||d==Dataset::NfcAfter);
}
static bool group_path(const char* path){
    constexpr char prefix[]="/maps/mapsdata/Waypoints/";
    if(!path||strncmp(path,prefix,sizeof(prefix)-1))return false;
    const char* name=path+sizeof(prefix)-1;size_t n=strlen(name);
    if(n<5||n>67||strcmp(name+n-4,".csv")||name[0]=='.')return false;
    for(auto* p=name;*p;++p)if(static_cast<unsigned char>(*p)<32||strchr("/\\:*?\"<>|",*p))return false;
    return true;
}
Result read_waypoint_group(const char* path,std::string& out){
    if(!group_path(path)){wipe(out);return Result::Invalid;}
    auto s=*spec(Dataset::Waypoints);s.path=path;return read_file(&s,out,true,data_format::Type::Waypoints);
}
Result write_waypoint_group(const char* path,const void* data,size_t size){
    if(!group_path(path)||data_format::identify(data,size)!=data_format::Type::Waypoints)return Result::Invalid;
    auto s=*spec(Dataset::Waypoints);s.path=path;return write_file(&s,data,size,true);
}
Result read_car_history(const char* path,std::string& out){
    if(!car_history::valid_path(path)){wipe(out);return Result::Invalid;}
    auto s=*spec(Dataset::CarHistory);s.path=path;return read_file(&s,out,true,data_format::Type::CarHistory);
}
Result write_car_history(const char* path,const void* data,size_t size){
    if(!car_history::valid_path(path)||data_format::identify(data,size)!=data_format::Type::CarHistory)return Result::Invalid;
    auto s=*spec(Dataset::CarHistory);s.path=path;return write_file(&s,data,size,true);
}
Result read_profiles(ToolId caller,std::string& out){
    wipe(out);if(caller!=ToolId::NfcSaved&&caller!=ToolId::NfcEmulator)return Result::Denied;
    std::lock_guard<std::mutex> guard(lock);const auto& s=*spec(Dataset::NfcProfiles);Policy p;if(!policy(s,p))return Result::Io;
    FlashPreferences kv;if(!kv.begin(profile_ns,false))return Result::Io;
    if(!kv.isKey(cipher_key)){
        if(p.sealed){kv.end();return Result::Authentication;}
        out=kv.getString(plain_key,"v1\n").c_str();bool healthy=kv.good();kv.end();if(!healthy){wipe(out);return Result::Io;}
        if(out.size()>s.limit){wipe(out);return Result::Limit;}return Result::Ok;
    }
    std::string cipher;char id[33]{};
    bool ok=profile_cipher(kv,cipher)&&id_from(cipher,id);kv.end();
    if(!ok||(p.id[0]&&strcmp(p.id,id)))return Result::Authentication;
    return decrypt_profiles(caller,cipher,id,out);
}
Result write_profiles(const std::string& data){
    const auto& s=*spec(Dataset::NfcProfiles);
    if(!authorized(s)||data.size()>s.limit||data.find(char(0))!=std::string::npos)return Result::Invalid;
    std::lock_guard<std::mutex> guard(lock);Policy p;if(!policy(s,p))return Result::Io;
    FlashPreferences kv;if(!kv.begin(profile_ns,false))return Result::Io;
    char id[33]{};bool had=kv.isKey(cipher_key);
    if(had){
        std::string cipher,old;
        if(!profile_cipher(kv,cipher)||!id_from(cipher,id)||(p.id[0]&&strcmp(p.id,id))){kv.end();return Result::Authentication;}
        auto rc=decrypt_profiles(ToolId::NfcSaved,cipher,id,old);wipe(old);
        if(rc!=Result::Ok){kv.end();return rc;}
    }else if(p.sealed){kv.end();return Result::Authentication;}
    else strcpy(id,p.id);
    if(!id[0]){
        bool ok=kv.putString(plain_key,data.c_str())==data.size();kv.end();return ok?Result::Ok:Result::Io;
    }
    Source src{reinterpret_cast<const uint8_t*>(data.data()),data.size()};std::string cipher;
    Output dst{cipher,size_t(encryption::vault_encrypted_size(s.limit))};auto e=vault::session_epoch();
    auto rc=vault::crypt_stream(ToolId::NfcSaved,id,true,data.size(),memory_read,&src,memory_write,&dst);
    if(rc!=Result::Ok||e!=vault::session_epoch()){kv.end();return rc==Result::Ok?Result::Locked:rc;}
    Policy prior=p;strcpy(p.id,id);p.sealed=true;
    if(!persist(s,p)){kv.end();return Result::Io;}
    if(kv.putBytes(cipher_key,cipher.data(),cipher.size())!=cipher.size()){persist(s,prior);kv.end();return Result::Io;}
    bool ok=kv.remove(plain_key);kv.end();return ok?Result::Ok:Result::Io;
}

// File names are deliberately restricted to ASCII FAT-safe identifiers.
static bool nfc_segment(const char* p,size_t n){
    if(!p||!n||n>24||p[0]==' '||p[n-1]==' ')return false;
    for(size_t i=0;i<n;++i){char c=p[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c==' '||c=='_'||c=='-'))return false;}
    return true;
}
bool nfc_file_path(Dataset d,const char* p){
    if(!p||strlen(p)>100)return false;
    const char* root=nullptr;const char* ext=nullptr;bool grouped=false;
    if(d==Dataset::NfcProfiles){
        if(!strncmp(p,"/nfc/profiles/",14)){root="/nfc/profiles/";ext=".nfc";grouped=true;}
        else if(!strncmp(p,"/nfc/exports/",13)){root="/nfc/exports/";size_t len=strlen(p);ext=len>=4&&!strcmp(p+len-4,".nfc")?".nfc":".ndef";}
    }else if(d==Dataset::NfcBefore){root="/nfc/snapshots/before/";ext=".nfs";}
    else if(d==Dataset::NfcAfter){
        if(!strncmp(p,"/nfc/exports/",13)){root="/nfc/exports/";ext=".diff";}
        else {root="/nfc/snapshots/after/";ext=".nfs";}
    }
    if(!root||strncmp(p,root,strlen(root)))return false;
    p+=strlen(root);
    if(grouped){auto* slash=strchr(p,'/');if(!slash||!nfc_segment(p,slash-p))return false;p=slash+1;}
    size_t n=strlen(p),e=strlen(ext);
    return n>e&&!strcmp(p+n-e,ext)&&nfc_segment(p,n-e);
}
static size_t nfc_file_limit(Dataset d,const char* path){
    if(d==Dataset::NfcProfiles)return 512;
    return !strncmp(path,"/nfc/exports/",13)?8192:1034;
}
static bool nfc_access(Dataset d){
    return d==Dataset::NfcProfiles?tool_policy_enabled("tool:nfc/saved"):
        tool_policy_enabled("tool:nfc/reader")&&tool_policy_enabled("tool:nfc/memory");
}
bool nfc_panel_access(){
    if(!tool_policy_enabled("Panel")||!nfc_access(Dataset::NfcProfiles)||vault::state()!=vault::State::Unlocked)return false;
    std::lock_guard<std::mutex> guard(lock);
    Policy p;if(!policy(*spec(Dataset::NfcProfiles),p))return false;
    if(!p.id[0])return true;
    vault::Grants grants;const auto epoch=vault::session_epoch();
    if(vault::get_grants(p.id,grants)!=Result::Ok||epoch!=vault::session_epoch()||vault::state()!=vault::State::Unlocked)return false;
    for(const auto& ref:grants.refs)if(!strcmp(ref,"Panel"))return true;
    return false;
}
bool nfc_comparison_policy_compatible(){
    Policy a,b;
    return policy(*spec(Dataset::NfcBefore),a)&&policy(*spec(Dataset::NfcAfter),b)&&(!a.id[0]||!strcmp(a.id,b.id));
}
Result read_nfc_file(Dataset d,const char* path,std::string& out){
    if(!nfc_file_path(d,path)||!nfc_access(d)){wipe(out);return Result::Denied;}
    auto s=*spec(d);s.path=path;s.limit=nfc_file_limit(d,path);return read_file(&s,out,true,data_format::Type::Unknown,true);
}
Result write_nfc_file(Dataset d,const char* path,const void* data,size_t size,bool replace){
    if(!nfc_file_path(d,path)||!nfc_access(d))return Result::Denied;
    if(!data||!size||size>nfc_file_limit(d,path))return Result::Invalid;
    if(d==Dataset::NfcAfter&&!strncmp(path,"/nfc/exports/",13)&&!nfc_comparison_policy_compatible())return Result::Denied;
    // If a legacy NVS profile policy is configured but not yet sealed, seal
    // the old dataset before the first SD write. Never strand plaintext NVS.
    if(d==Dataset::NfcProfiles){
        Policy p;if(!policy(*spec(d),p))return Result::Io;
        if(p.id[0]&&!p.sealed){
            std::string old;auto rc=read_profiles(ToolId::NfcSaved,old);
            if(rc==Result::Ok)rc=write_profiles(old);
            wipe(old);if(rc!=Result::Ok)return rc;
        }
    }
    auto s=*spec(d);s.path=path;s.limit=nfc_file_limit(d,path);
    // When first sealing a capture policy, protect a pre-existing fixed
    // capture too, otherwise the shared sealed policy would strand it.
    if(d==Dataset::NfcBefore||d==Dataset::NfcAfter){
        Policy p;if(!policy(*spec(d),p))return Result::Io;
        if(p.id[0]&&!p.sealed){
            bool exists=false;{StorageAccess access;if(!access)return Result::Io;exists=SD.exists(spec(d)->path);}
            if(exists){
                std::string old;auto rc=read(d,old);
                if(rc==Result::Ok)rc=write(d,old.data(),old.size());
                wipe(old);if(rc!=Result::Ok)return rc;
            }
        }
    }
    // Lazily repair only the named ancestors, never scan the card.
    {StorageAccess access;if(!access)return Result::Io;
     char parent[101];strcpy(parent,path);
     for(char* q=parent+1;*q;++q)if(*q=='/'){*q=0;bool ok=SD.exists(parent)||SD.mkdir(parent);*q='/';if(!ok)return Result::Io;}}
    return write_file(&s,data,size,true,replace?2:1);
}
Result remove_nfc_file(Dataset d,const char* path){
    const auto gen=storage_stats().media_generation,epoch=vault::session_epoch();
    std::string content;auto rc=read_nfc_file(d,path,content);wipe(content);
    if(rc!=Result::Ok)return rc;
    StorageAccess access;if(!access)return Result::Io;
    if(!current(gen)||epoch!=vault::session_epoch())return Result::Io;
    return SD.remove(path)?Result::Ok:Result::Io;
}

}
