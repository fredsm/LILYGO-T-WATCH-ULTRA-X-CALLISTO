#include "diagnostic_log.h"
#include "vault_manager.h"
#include "memory_manager.h"
#include "encryption_manager.h"
#include "encryption_sd.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include "tool_policy.h"
#include "secure_storage.h"
#include <SD.h>
#include <Preferences.h>
#include <Arduino.h>
#include <atomic>
#include <mutex>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <algorithm>
#include <new>

namespace vault {
namespace {
using encryption::KeyMode;using encryption::KeyView;
constexpr char ns[]="vault_v1",root[]="/Vault",backups[]="/VaultBackups";
constexpr size_t wrap_size=72;
record_mirror::Store& store(){return record_mirror::vault_store();}
struct Secret {
    uint8_t data[16]{};
    ~Secret(){encryption::clear(data,sizeof(data));}
    KeyView view()const{return {KeyMode::Raw,data,sizeof(data)};}
};
template<class T> struct Heap {
    T* p=nullptr;
    Heap(){p=static_cast<T*>(tw_memory::allocate(MemoryOwner::Vault,sizeof(T)));if(p){new(p) T{};}}
    ~Heap(){if(p){encryption::clear(p,sizeof(T));tw_memory::release(MemoryOwner::Vault,p,sizeof(T));}}
    explicit operator bool()const{return p;}
    T& operator*(){return *p;}
    T* operator->(){return p;}
};
struct Item {
    char id[id_size],blob[id_size],file[id_size];
    uint8_t kind;
    uint8_t master[wrap_size],device[wrap_size];
    Grants grants;
};
// Every field is a byte array; stable, fixed-size data format. Key wrappers
// are encrypted TENC containers, not raw keys. Index is itself authenticated.
struct Index {
    char magic[8];char token[id_size];uint8_t count;
    uint8_t master[wrap_size]; Item items[max_records];
    char references[max_records][reference_size]; // v2 append-only extension; v1 record blobs unchanged
};
struct Content {char id[id_size];Record record;};
struct EntryArray {Entry records[max_records];};
constexpr size_t legacy_index_size=offsetof(Index,references);
static_assert(legacy_index_size==12210,"Preserve exact v1 index layout");
static_assert(sizeof(Index)<32768,"Bounded manifest");
constexpr char wifi_prefix[]="wifi-ssid-";
std::mutex mutex;
std::atomic<State> mode{State::Locked};
std::atomic<bool> exists{false};
std::atomic<unsigned> epoch{0};
std::atomic<uint32_t> grants_revision{0};
encryption::SessionKey master;
constexpr size_t history_capacity=32;
Audit* history=nullptr;size_t head=0,used=0;
struct Guard {
    std::unique_lock<std::mutex> lock;
    Guard():lock(mutex){if(mode.load()!=State::Unlocked)master.reset();}
    ~Guard(){if(mode.load()!=State::Unlocked)master.reset();}
};
void log_access(const char* ref,const char* id,Result result){
    // Keep the ring out of internal RAM and do not reserve it before first use.
    if(!history){
        history=static_cast<Audit*>(tw_memory::allocate(MemoryOwner::VaultAudit,history_capacity*sizeof(Audit)));
        if(!history)return; // best-effort audit; never weakens the access decision
        for(size_t i=0;i<history_capacity;++i)new(history+i) Audit{};
    }
    auto& a=history[head];a=Audit{};a.time_ms=millis();a.result=result;
    if(ref)snprintf(a.tool,sizeof(a.tool),"%s",ref);
    if(id&&strlen(id)==32){bool valid=true;for(unsigned i=0;i<32;++i)if(!((id[i]>='0'&&id[i]<='9')||(id[i]>='a'&&id[i]<='f')))valid=false;if(valid)snprintf(a.id,sizeof(a.id),"%s",id);}
    head=(head+1)%history_capacity;if(used<history_capacity)++used;
}
bool hex(const char* s,size_t n){
    if(!s||strlen(s)!=n)return false;
    for(size_t i=0;i<n;++i)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
    return true;
}
void encode(const uint8_t* p,char* out){constexpr char digits[]="0123456789abcdef";for(unsigned i=0;i<16;i++){out[2*i]=digits[p[i]>>4];out[2*i+1]=digits[p[i]&15];}out[32]=0;}
bool random_id(char* out){Secret s;if(!encryption::generate_key(s.data))return false;encode(s.data,out);return true;}
bool terminated(const char* p,size_t n){return memchr(p,0,n)!=nullptr;}
bool good_id(const char* p){return terminated(p,id_size)&&hex(p,32);}
bool unreserved(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~';}
bool upper_hex(char c){return (c>='0'&&c<='9')||(c>='A'&&c<='F');}
bool valid_reference(const char* ref){
    if(!ref||!terminated(ref,reference_size)||!*ref)return false;
    const char* first=strchr(ref,'-');const char* second=first?strchr(first+1,'-'):nullptr;
    if(!first||first==ref||!second||second==first+1||!second[1])return false;
    for(auto* p=ref;*p;++p){if(unreserved((unsigned char)*p))continue;
        if(*p!='%'||!p[1]||!p[2]||!upper_hex(p[1])||!upper_hex(p[2]))return false;p+=2;
    }
    return true;
}
bool wifi_reference(const char* ref){return ref&&!strncmp(ref,wifi_prefix,sizeof(wifi_prefix)-1);}
bool valid_record(const Record& r){
    for(const auto& f:r.fields)if(!terminated(f.name,sizeof(f.name))||!terminated(f.value,sizeof(f.value)))return false;
    return uint8_t(r.kind)<=uint8_t(Kind::Key)&&terminated(r.title,sizeof(r.title))&&r.title[0]&&
        terminated(r.user,sizeof(r.user))&&terminated(r.secret,sizeof(r.secret))&&terminated(r.detail,sizeof(r.detail))&&r.preferred<=1&&
        (r.kind!=Kind::Key||(!r.secret[0]&&!r.user[0]))&&
        (r.kind!=Kind::Wifi||(strlen(r.title)<=32&&strlen(r.secret)<=63));
}
bool allowed(const Grants& grants,const char* ref){
    for(const auto& p:grants.refs)if(p[0]&&!strcmp(canonical_tool_reference(p),canonical_tool_reference(ref)))return true;return false;
}
bool has_grant(const Grants& grants){for(const auto& p:grants.refs)if(p[0])return true;return false;}
bool valid_grants(const Grants& grants,bool known=true){
    for(unsigned i=0;i<max_grants;++i){
        const auto& p=grants.refs[i];if(!terminated(p,sizeof(p)))return false;
        if(!p[0])continue;
        if(known&&tool_catalog_index(p)<0&&strcmp(p,sdk_https_grant)&&strcmp(p,addon_download_grant))return false;
        for(unsigned j=0;j<i;++j)if(!strcmp(canonical_tool_reference(p),canonical_tool_reference(grants.refs[j])))return false;
    }return true;
}
bool valid_index(const Index& idx){
    if((memcmp(idx.magic,"TVAULT1",8)&&memcmp(idx.magic,"TVAULT2",8))||!good_id(idx.token)||idx.count>max_records)return false;
    for(unsigned i=0;i<idx.count;++i){const auto& x=idx.items[i];
        if(!good_id(x.id)||!good_id(x.blob)||!terminated(x.file,id_size)||uint8_t(x.kind)>uint8_t(Kind::Key)||
           (x.file[0]&&!good_id(x.file))||((x.kind==uint8_t(Kind::File))!=bool(x.file[0]))||!valid_grants(x.grants,false))return false;
        const auto* ref=idx.references[i];
        if(!terminated(ref,reference_size)||(ref[0]&&(!valid_reference(ref)||(wifi_reference(ref)!=(x.kind==uint8_t(Kind::Wifi))))))return false;
        for(unsigned j=0;j<i;++j)if(!strcmp(x.id,idx.items[j].id)||(ref[0]&&!strcmp(ref,idx.references[j])))return false;
    }return true;
}
bool wrap(KeyView key,const Secret& value,uint8_t* out){size_t n=0;return encryption::encrypt(key,value.data,16,out,wrap_size,n)==encryption::Result::Ok&&n==wrap_size;}
bool unwrap(KeyView key,const uint8_t* in,Secret& value){size_t n=0;return encryption::decrypt(key,in,wrap_size,value.data,16,n)==encryption::Result::Ok&&n==16;}
bool device_key(Secret& key,bool provision=false){
    Preferences p;if(!p.begin(ns,!provision))return false;
    const size_t n=p.getBytesLength("device");
    bool ok=n==16&&p.getBytes("device",key.data,16)==16;
    if(!ok&&provision&&n==0&&!p.isKey("device")&&!exists.load()&&encryption::generate_key(key.data))
        ok=p.putBytes("device",key.data,16)==16;
    p.end();return ok;
}
bool anchor(char out[35]){
    Preferences p;if(!p.begin(ns,true))return false;String s=p.getString("anchor","");p.end();
    if(s.length()!=33||(s[0]!='0'&&s[0]!='1')||!hex(s.c_str()+1,32))return false;strcpy(out,s.c_str());return true;
}
bool store_anchor(const char* token,char slot){
    char a[35];snprintf(a,sizeof(a),"%c%s",slot,token);
    Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putString("anchor",a)==33;p.end();return ok;
}
bool persist_lock(bool locked){Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putBool("full",locked)!=0;p.end();return ok;}
std::string index_path(char slot){return std::string(root)+"/index"+slot+".tenc";}
std::string blob_path(const char* id,const char* dir=root){return std::string(dir)+"/"+id+".tenc";}
bool read_bytes(const std::string& path,uint8_t* out,size_t n){
    auto f=store().open(path.c_str(),FILE_READ);bool ok=f&&f.size()==n&&f.read(out,n)==n;f.close();return ok;
}
bool write_bytes(const std::string& path,const uint8_t* in,size_t n){
    auto f=store().open(path.c_str(),FILE_WRITE);bool ok=f&&f.write(in,n)==n;f.flush();f.close();
    if(!ok)return false;auto check=store().open(path.c_str(),FILE_READ);
    ok=check&&check.size()==n;check.close();return ok;
}
// Callers already hold a StorageAccess lease. Stream directly between FAT
// and the authenticated chunk engine; no full ciphertext allocation.
struct Transfer {const uint8_t* source;uint8_t* dest;size_t left;bool compare;};
bool read_transfer(void* v,uint8_t* p,size_t n){
    auto& t=*static_cast<Transfer*>(v);if(n>t.left)return false;
    memcpy(p,t.source,n);t.source+=n;t.left-=n;return true;
}
bool write_transfer(void* v,const uint8_t* p,size_t n){
    auto& t=*static_cast<Transfer*>(v);if(n>t.left)return false;
    if(t.compare){if(memcmp(t.source,p,n))return false;t.source+=n;}
    else{memcpy(t.dest,p,n);t.dest+=n;}
    t.left-=n;return true;
}
bool file_read(void* v,uint8_t* p,size_t n){return static_cast<File*>(v)->read(p,n)==n;}
bool file_write(void* v,const uint8_t* p,size_t n){return static_cast<File*>(v)->write(p,n)==n;}
Result decode_cipher(const std::string& path,KeyView key,Transfer& t,size_t n){
    auto f=store().open(path.c_str(),FILE_READ);
    const auto cap=encryption::encrypted_size(n);
    auto rc=f&&cap&&f.size()==cap?encryption::decrypt_stream(key,cap,file_read,&f,write_transfer,&t):encryption::Result::Io;
    f.close();
    return rc==encryption::Result::Ok&&!t.left?Result::Ok:rc==encryption::Result::Authentication?Result::Authentication:rc==encryption::Result::NoMemory?Result::Limit:Result::Io;
}
Result read_cipher(const std::string& path,KeyView key,void* out,size_t n){
    Transfer t{nullptr,static_cast<uint8_t*>(out),n,false};
    auto rc=decode_cipher(path,key,t,n);
    if(rc!=Result::Ok)encryption::clear(out,n);
    return rc;
}
Result verify_cipher(const std::string& path,KeyView key,const void* expected,size_t n){
    Transfer t{static_cast<const uint8_t*>(expected),nullptr,n,true};
    return decode_cipher(path,key,t,n);
}
Result write_cipher(const std::string& path,KeyView key,const void* in,size_t n){
    auto f=store().open(path.c_str(),FILE_WRITE);
    Transfer t{static_cast<const uint8_t*>(in),nullptr,n,false};
    auto rc=f?encryption::encrypt_stream(key,n,read_transfer,&t,file_write,&f):encryption::Result::Io;
    f.flush();f.close();
    if(rc!=encryption::Result::Ok||t.left)return rc==encryption::Result::NoMemory?Result::Limit:Result::Io;
    auto check=store().open(path.c_str(),FILE_READ);
    bool ok=check&&check.size()==encryption::encrypted_size(n);check.close();
    return ok?Result::Ok:Result::Io;
}
// Decode only the exact authenticated format present, never a stale slot.
Result read_index(const std::string& path,KeyView key,Index& idx){
    auto f=store().open(path.c_str(),FILE_READ);if(!f)return Result::Io;auto size=f.size();f.close();
    size_t plain=size==encryption::encrypted_size(sizeof(Index))?sizeof(Index):size==encryption::encrypted_size(legacy_index_size)?legacy_index_size:0;
    if(!plain)return Result::Authentication;
    memset(&idx,0,sizeof(idx));auto rc=read_cipher(path,key,&idx,plain);if(rc!=Result::Ok)return rc;
    const char* magic=plain==sizeof(Index)?"TVAULT2":"TVAULT1";
    return !memcmp(idx.magic,magic,8)&&valid_index(idx)?Result::Ok:Result::Authentication;
}
Result load(Index& idx,Secret& device){
    char a[35];if(!exists.load()||!anchor(a)||!device_key(device))return Result::Missing;
    auto rc=read_index(index_path(a[0]),device.view(),idx);
    if(rc!=Result::Ok)return rc;return valid_index(idx)&&!strcmp(idx.token,a+1)?Result::Ok:Result::Authentication;
}
Result commit(Index& idx,Secret& device,uint32_t expected=UINT32_MAX){
    if(expected!=UINT32_MAX&&(epoch.load()!=expected||mode.load()!=State::Unlocked))return Result::Locked;
    char a[35];bool have=anchor(a);char slot=have&&a[0]=='0'?'1':'0';
    // The previous active slot and record contents survive until the NVS
    // anchor commits. Never accept a stale SD index with a different token.
    if(!random_id(idx.token))return Result::Io;
    memcpy(idx.magic,"TVAULT2",8);
    auto path=index_path(slot);auto rc=write_cipher(path,device.view(),&idx,sizeof(idx));
    if(rc!=Result::Ok||verify_cipher(path,device.view(),&idx,sizeof(idx))!=Result::Ok)return Result::Io;
    // A lock during an expensive passphrase change must not publish an
    // uncommitted index. The old anchored slot stays authoritative.
    if(expected!=UINT32_MAX&&(epoch.load()!=expected||mode.load()!=State::Unlocked))return Result::Locked;
    if(!store_anchor(idx.token,slot))return Result::Io;
    exists.store(true);store().changed();return Result::Ok;
}
Item* find(Index& idx,const char* id){
    if(!id)return nullptr;for(unsigned i=0;i<idx.count;++i)if(!strcmp(id,idx.items[i].id))return &idx.items[i];return nullptr;
}
Item* find_reference(Index& idx,const char* ref){
    if(!valid_reference(ref))return nullptr;
    for(unsigned i=0;i<idx.count;++i)if(!strcmp(ref,idx.references[i]))return &idx.items[i];return nullptr;
}
Item* resolve(Index& idx,const char* id){auto* item=find(idx,id);return item?item:find_reference(idx,id);}
char* reference_for(Index& idx,const Item& item){return idx.references[&item-idx.items];}
Result assign_reference(Index& idx,Item* item,const Record& record,const char* requested,char out[reference_size]){
    out[0]=0;
    if(record.kind==Kind::Wifi){if(!make_reference("wifi","ssid",record.title,out))return Result::Invalid;}
    else if(requested&&*requested){if(!valid_reference(requested)||wifi_reference(requested))return Result::Invalid;strcpy(out,requested);}
    else if(!requested&&item)strcpy(out,reference_for(idx,*item));
    auto* existing=out[0]?find_reference(idx,out):nullptr;
    return existing&&existing!=item?Result::Exists:Result::Ok;
}
bool new_blob(char* id){for(int i=0;i<4;i++)if(random_id(id)&&!store().exists(blob_path(id).c_str()))return true;return false;}
bool record_key(const Item& item,Secret& value,Secret& device,bool admin){
    return admin?unwrap(master.view(),item.master,value):unwrap(device.view(),item.device,value);
}
Result read_record(const Item& item,Secret& key,Record& out,const char* dir=root){
    Heap<Content> data;if(!data)return Result::Limit;
    auto rc=read_cipher(blob_path(item.blob,dir),key.view(),data.p,sizeof(Content));
    if(rc!=Result::Ok)return rc;
    if(!terminated(data->id,sizeof(data->id))||strcmp(item.id,data->id)||!valid_record(data->record)||uint8_t(data->record.kind)!=item.kind)return Result::Authentication;
    out=data->record;return Result::Ok;
}
// Legacy records retain their immutable ID and blob. First duplicate wins;
// remaining legacy duplicates remain accessible by ID without ambiguity.
bool derive_wifi(Index& idx,Item& item,const Record& record){
    auto* dest=reference_for(idx,item);if(record.kind!=Kind::Wifi||*dest)return false;
    char name[reference_size];if(!make_reference("wifi","ssid",record.title,name)||find_reference(idx,name))return false;
    strcpy(dest,name);return true;
}
bool populate_wifi(Index& idx,KeyView key){
    bool changed=false;
    for(unsigned i=0;i<idx.count;++i){auto& item=idx.items[i];if(item.kind!=uint8_t(Kind::Wifi)||idx.references[i][0])continue;
        Secret rk;Heap<Record> r;
        if(r&&unwrap(key,item.master,rk)&&read_record(item,rk,*r)==Result::Ok)changed=derive_wifi(idx,item,*r)||changed;
    }
    return changed;
}
Result write_record(Item& item,const Record& record,Secret& key){
    Heap<Content> data;if(!data)return Result::Limit;
    strcpy(data->id,item.id);data->record=record;
    if(!new_blob(item.blob))return Result::Io;
    auto rc=write_cipher(blob_path(item.blob),key.view(),data.p,sizeof(Content));
    if(rc!=Result::Ok)return rc;
    if(verify_cipher(blob_path(item.blob),key.view(),data.p,sizeof(Content))!=Result::Ok)return Result::Io;
    return Result::Ok;
}
bool admin(){return mode.load()==State::Unlocked&&encryption::valid_key(master.view());}
bool unchanged(unsigned e){return epoch.load()==e&&mode.load()==State::Unlocked;}
KeyView phrase(const char* s){return {KeyMode::Passphrase,reinterpret_cast<const uint8_t*>(s),s?strlen(s):0,true};}
Result get_record(Index& idx,Secret& device,const char* caller,const char* id,Record& out){
    unsigned version=epoch.load();auto current=mode.load();if(current==State::Locked)return Result::Locked;
    auto* item=find(idx,id);if(!item)return Result::Missing;
    bool use_master=current==State::Unlocked&&admin();
    if(!use_master&&!allowed(item->grants,caller))return Result::Denied;
    Secret key;
    if(!record_key(*item,key,device,use_master))return Result::Authentication;
    auto rc=read_record(*item,key,out);
    if(epoch.load()!=version||mode.load()==State::Locked||(use_master&&mode.load()!=State::Unlocked)){encryption::clear(&out,sizeof(out));return Result::Locked;}
    return rc;
}
encryption::Result read_attachment(const std::string& path,KeyView key,encryption::Write writer=nullptr,void* ctx=nullptr){
    auto f=store().open(path.c_str(),FILE_READ);if(!f)return encryption::Result::Io;
    auto rc=encryption::decrypt_stream(key,f.size(),file_read,&f,nullptr,nullptr);
    if(rc==encryption::Result::Ok&&writer)rc=f.seek(0)?encryption::decrypt_stream(key,f.size(),file_read,&f,writer,ctx):encryption::Result::Io;
    f.close();return rc;
}
bool import_attachment(const char* source,const std::string& dest,KeyView key,uint32_t gen){
    if(!source||store().owns(source)||!record_mirror::sd_current(gen))return false;
    auto in=SD.open(source,FILE_READ);if(!in)return false;
#ifndef TWATCH_SIMULATOR
    if(in.isDirectory())return false;
#endif
    auto bytes=encryption::encrypted_size(in.size());
    if(!bytes||bytes>UINT32_MAX)return false;
    {
        auto total=FFat.totalBytes(),used=FFat.usedBytes();
        if(total<used||total-used<bytes+256*1024)return false;
    }
    auto out=store().open(dest.c_str(),FILE_WRITE);
    struct Io{File* f;uint32_t gen;};
    Io reader{&in,gen},writer{&out,gen};
    auto read=[](void* p,uint8_t* data,size_t n){auto& io=*static_cast<Io*>(p);return record_mirror::sd_current(io.gen)&&io.f->read(data,n)==n;};
    auto write=[](void* p,const uint8_t* data,size_t n){auto& io=*static_cast<Io*>(p);return record_mirror::sd_current(io.gen)&&io.f->write(data,n)==n;};
    bool ok=out&&encryption::encrypt_stream(key,in.size(),read,&reader,write,&writer)==encryption::Result::Ok;
    out.flush();out.close();in.close();
    if(ok)ok=record_mirror::sd_current(gen)&&read_attachment(dest,key)==encryption::Result::Ok;
    if(!ok)store().remove(dest.c_str());return ok;
}
Result add_locked(Index& idx,Secret& device,const Record& record,const Grants& grants,const char* file,char* out_id,uint32_t gen,unsigned version,const char* requested){
    if(idx.count>=max_records)return Result::Limit;
    populate_wifi(idx,master.view());
    char reference[reference_size]{};auto assigned=assign_reference(idx,nullptr,record,requested,reference);if(assigned!=Result::Ok)return assigned;
    Item item{};if(!random_id(item.id)||find(idx,item.id))return Result::Io;
    Secret key;if(!encryption::generate_key(key.data)||!wrap(master.view(),key,item.master))return Result::Io;
    item.kind=uint8_t(record.kind);item.grants=grants;
    if(has_grant(grants)&&!wrap(device.view(),key,item.device))return Result::Io;
    if(file){
        if(!new_blob(item.file))return Result::Io;
        if(!import_attachment(file,blob_path(item.file),key.view(),gen))return Result::Io;
    }
    auto rc=write_record(item,record,key);
    if(rc==Result::Ok&&unchanged(version)){strcpy(idx.references[idx.count],reference);idx.items[idx.count++]=item;rc=commit(idx,device);}else if(rc==Result::Ok)rc=Result::Locked;
    if(rc!=Result::Ok){if(item.blob[0])store().remove(blob_path(item.blob).c_str());if(item.file[0])store().remove(blob_path(item.file).c_str());}
    if(rc==Result::Ok&&out_id)strcpy(out_id,item.id);
    return rc;
}
bool valid_name(const char* n){if(!n||!n[0]||strlen(n)>48)return false;for(;*n;++n)if(!((*n>='a'&&*n<='z')||(*n>='A'&&*n<='Z')||(*n>='0'&&*n<='9')||*n=='-'||*n=='_'))return false;return true;}
bool copy_cipher(const std::string& src,const std::string& dest,uint32_t gen){
    if(store().exists(dest.c_str()))return false;auto in=store().open(src.c_str(),FILE_READ);if(!in)return false;
    if(store().owns(dest.c_str())){auto total=FFat.totalBytes(),used=FFat.usedBytes();if(total<used||total-used<in.size()+256*1024)return false;}
    auto out=store().open(dest.c_str(),FILE_WRITE);
    auto* buf=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::Vault,4096));bool ok=out&&buf;size_t left=in.size();
    while(ok&&left){size_t n=std::min<size_t>(left,4096);ok=record_mirror::sd_current(gen)&&in.read(buf,n)==n&&out.write(buf,n)==n;left-=n;
#ifndef TWATCH_SIMULATOR
        delay(1);
#endif
    }
    out.flush();out.close();in.close();tw_memory::release(MemoryOwner::Vault,buf,4096);if(!ok&&record_mirror::sd_current(gen))store().remove(dest.c_str());return ok;
}
bool managed_path(const std::string& p){
    if(p==index_path('0')||p==index_path('1'))return true;
    return p.size()==7+32+5&&p.compare(0,7,"/Vault/")==0&&p.compare(p.size()-5,5,".tenc")==0&&hex(p.substr(7,32).c_str(),32);
}
bool describe_store(record_mirror::Store&,record_mirror::Paths& paths){
    char a[35];if(!anchor(a)){
        return !store().exists(index_path('0').c_str())&&!store().exists(index_path('1').c_str());
    }
    Secret device;Heap<Index> idx;if(!idx||!device_key(device))return false;
    auto index=index_path(a[0]);
    if(read_index(index,device.view(),*idx)!=Result::Ok||strcmp(idx->token,a+1))return false;
    for(unsigned i=0;i<idx->count;++i){
        auto& item=idx->items[i];paths.push_back(blob_path(item.blob));
        if(item.file[0])paths.push_back(blob_path(item.file));
    }
    paths.push_back(index);return true;
}

}
bool make_reference(const char* tool,const char* feature,const char* item,char out[reference_size]){
    if(!out)return false;out[0]=0;
    auto component=[](const char* p){if(!p||!*p||*p=='-')return false;for(;*p;++p)if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||(*p=='-'&&p[1])))return false;return true;};
    if(!component(tool)||!component(feature)||!item||!*item)return false;
    size_t n=strlen(tool)+strlen(feature)+2;if(n>=reference_size)return false;
    snprintf(out,reference_size,"%s-%s-",tool,feature);constexpr char digits[]="0123456789ABCDEF";
    for(auto* p=reinterpret_cast<const unsigned char*>(item);*p;++p){
        size_t width=unreserved(*p)?1:3;if(n+width>=reference_size){out[0]=0;return false;}
        if(width==1)out[n++]=char(*p);else{out[n++]='%';out[n++]=digits[*p>>4];out[n++]=digits[*p&15];}
    }
    out[n]=0;return true;
}
bool valid_named_reference(const char* reference){return valid_reference(reference)&&!wifi_reference(reference);}
void init(){
    store().describe=describe_store;store().managed=managed_path;
    Guard guard;master.reset();++epoch;Preferences p;
    if(!p.begin(ns,false)){exists.store(true);mode.store(State::Locked);return;}
    bool saved=p.isKey("anchor"),full=p.getBool("full",false);p.end();
    record_mirror::Access access(store());
    bool orphan=access&&!saved&&(store().exists(index_path('0').c_str())||store().exists(index_path('1').c_str()));
    exists.store(saved||orphan);
    mode.store(full||orphan?State::Locked:State::PermittedLock);
}
bool configured(){return exists.load();}
State state(){return mode.load();}
uint32_t session_epoch(){return epoch.load();}
uint32_t grant_revision(){return grants_revision.load();}
const char* text(Result r){switch(r){case Result::Ok:return "Completed";case Result::Locked:return "Vault locked";case Result::Denied:return "Access denied";case Result::Invalid:return "Invalid input";case Result::Authentication:return "Wrong passphrase or damaged Vault";case Result::Io:return "Storage unavailable or write failed";case Result::Missing:return "Vault or record missing";case Result::Exists:return "Already exists";case Result::Limit:return "Vault limit or memory unavailable";default:return "Busy";}}
const char* kind_text(Kind k){switch(k){case Kind::Note:return "Secure Note";case Kind::Credential:return "Credential";case Kind::Wifi:return "WiFi Network";case Kind::Api:return "API Secret";case Kind::Code:return "Access Code";case Kind::Custom:return "Custom Record";case Kind::File:return "Secure File";case Kind::Key:return "Encryption Key";default:return "Unknown";}}
void auto_lock(){
    State expected=State::Unlocked;
    // Cancel pending unlocks even when presently permitted/full locked.
    ++epoch;
    if(mode.compare_exchange_strong(expected,State::PermittedLock)) CALLISTO_LOG(ToolId::Vault, Info, VaultLocked);
    if(mutex.try_lock()){master.reset();mutex.unlock();}
}
Result set_locked(){mode.store(State::Locked);++epoch;Guard guard;mode.store(State::Locked);master.reset();return persist_lock(true)?Result::Ok:Result::Io;}
Result set_permitted(){
    Guard guard;if(!admin())return Result::Locked;
    if(!persist_lock(false))return Result::Io;
    State expected=State::Unlocked;
    if(!mode.compare_exchange_strong(expected,State::PermittedLock)){master.reset();return Result::Locked;}
    ++epoch;master.reset();return Result::Ok;
}
Result create(const char* passphrase,uint32_t expected){
    Guard guard;if(expected!=UINT32_MAX&&epoch.load()!=expected)return Result::Locked;if(exists.load())return Result::Exists;if(!encryption::valid_key(phrase(passphrase)))return Result::Invalid;
    record_mirror::Access access(store());if(!access)return Result::Io;
    if(store().exists(index_path('0').c_str())||store().exists(index_path('1').c_str()))return Result::Exists;
    unsigned version=epoch.load();
    Secret device,key;Heap<Index> idx;if(!idx)return Result::Limit;
    if(!device_key(device,true)||!encryption::generate_key(key.data)||!wrap(phrase(passphrase),key,idx->master))return Result::Io;
    if(epoch.load()!=version)return Result::Locked;
    memcpy(idx->magic,"TVAULT2",8);if(!store().exists(root)&&!store().mkdir(root))return Result::Io;
    auto rc=commit(*idx,device);if(rc!=Result::Ok)return rc;
    if(!persist_lock(false))return Result::Io;
    if(epoch.load()==version){master.set(key.view());mode.store(State::Unlocked);if(epoch.load()!=version){if(mode.load()!=State::Locked)mode.store(State::PermittedLock);master.reset();}}
    return Result::Ok;
}
Result unlock(const char* passphrase,uint32_t expected){
    Guard guard;if(expected!=UINT32_MAX&&epoch.load()!=expected)return Result::Locked;if(!encryption::valid_key(phrase(passphrase)))return Result::Invalid;
    record_mirror::Access access(store());if(!access)return Result::Io;Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;
    unsigned version=epoch.load();State prior=mode.load();auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;
    if(!unwrap(phrase(passphrase),idx->master,key))return Result::Authentication;
    // Reload after interrupted power transition; never leave a master key
    // active if screen-off/exit occurred during PBKDF2.
    if(epoch.load()!=version)return Result::Locked;
    if(!persist_lock(false))return Result::Io;
    master.set(key.view());
    if(epoch.load()!=version||!mode.compare_exchange_strong(prior,State::Unlocked)){master.reset();return Result::Locked;}
    if(epoch.load()!=version){
        State unlocked=State::Unlocked;mode.compare_exchange_strong(unlocked,State::PermittedLock);
        master.reset();return Result::Locked;
    }
    // Upgrade only at an explicit admin unlock. A failed write leaves the
    // previous anchored index readable; retry on a later unlock.
    if(populate_wifi(*idx,key.view())&&unchanged(version))commit(*idx,device);
    return unchanged(version)?Result::Ok:Result::Locked;
}
Result change_passphrase(const char* current,const char* replacement,uint32_t expected){
    Guard guard;
    if(!admin()||(expected!=UINT32_MAX&&epoch.load()!=expected))return Result::Locked;
    if(!encryption::valid_key(phrase(current))||!encryption::valid_key(phrase(replacement))||
       !strcmp(current,replacement))return Result::Invalid;
    record_mirror::Access access(store());if(!access)return Result::Io;
    const unsigned version=epoch.load();
    Heap<Index> idx;Secret device,key,check;if(!idx)return Result::Limit;
    auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;
    if(!unwrap(phrase(current),idx->master,key))return Result::Authentication;
    if(!unchanged(version))return Result::Locked;
    // Authenticate against the existing session as well as the anchored
    // index. The random master and all record/device key wrappers stay intact.
    const auto active=master.view();
    uint8_t diff=0;
    if(active.size!=sizeof(key.data))return Result::Authentication;
    for(size_t i=0;i<sizeof(key.data);++i)diff|=active.data[i]^key.data[i];
    if(diff)return Result::Authentication;
    if(!wrap(phrase(replacement),key,idx->master)||
       !unwrap(phrase(replacement),idx->master,check))return Result::Io;
    diff=0;for(size_t i=0;i<sizeof(key.data);++i)diff|=key.data[i]^check.data[i];
    if(diff)return Result::Io;
    // Commit writes and authenticates the alternate slot before switching
    // the NVS anchor. A failed write never replaces the old passphrase.
    if(!unchanged(version))return Result::Locked;
    return commit(*idx,device,version);
}
Result list(Entry* out,size_t capacity,size_t& count){
    count=0;Guard guard;if(!admin())return Result::Locked;record_mirror::Access access(store());if(!access)return Result::Io;
    Heap<Index> idx;Secret device;if(!idx)return Result::Limit;auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;
    unsigned version=epoch.load();populate_wifi(*idx,master.view());if(!out||capacity<idx->count)return Result::Limit;
    for(unsigned i=0;i<idx->count;++i){Secret key;Heap<Record> record;auto& item=idx->items[i];
        if(!record||!record_key(item,key,device,true)||(rc=read_record(item,key,*record))!=Result::Ok){encryption::clear(out,capacity*sizeof(Entry));return Result::Io;}
        strcpy(out[i].id,item.id);strcpy(out[i].title,record->title);out[i].kind=record->kind;strcpy(out[i].reference,idx->references[i]);
    }
    if(!unchanged(version)){encryption::clear(out,capacity*sizeof(Entry));return Result::Locked;}count=idx->count;return Result::Ok;
}
Result read_user(const char* id,Record& out,char* reference){
    if(reference)reference[0]=0;
    encryption::clear(&out,sizeof(out));Guard guard;if(!admin())return Result::Locked;record_mirror::Access access(store());if(!access)return Result::Io;
    Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=find(*idx,id);
    if(!item)return Result::Missing;unsigned version=epoch.load();if(!record_key(*item,key,device,true))return Result::Authentication;
    rc=read_record(*item,key,out);if(reference)populate_wifi(*idx,master.view());if(!unchanged(version)){encryption::clear(&out,sizeof(out));return Result::Locked;}
    if(rc==Result::Ok&&reference)strcpy(reference,reference_for(*idx,*item));return rc;
}
Result get_grants(const char* id,Grants& grants){
    grants=Grants{};Guard guard;if(!admin())return Result::Locked;record_mirror::Access access(store());if(!access)return Result::Io;
    Heap<Index> idx;Secret device;if(!idx)return Result::Limit;auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=find(*idx,id);if(!item)return Result::Missing;
    if(!admin())return Result::Locked;grants=item->grants;for(auto& ref:grants.refs){const char* name=canonical_tool_reference(ref);if(name!=ref)snprintf(ref,sizeof(ref),"%s",name);}
    return Result::Ok;
}
Result set_grants(const char* id,const Grants& grants){
    Guard guard;if(!admin())return Result::Locked;if(!valid_grants(grants))return Result::Invalid;record_mirror::Access access(store());if(!access)return Result::Io;
    unsigned version=epoch.load();Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;
    auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=find(*idx,id);if(!item)return Result::Missing;
    if(!record_key(*item,key,device,true))return Result::Authentication;
    item->grants=grants;encryption::clear(item->device,sizeof(item->device));
    if(has_grant(grants)&&!wrap(device.view(),key,item->device))return Result::Io;
    if(!unchanged(version))return Result::Locked;
    // Invalidate outstanding NFC approvals before publishing permissions.
    // A failed commit conservatively requires fresh approval too.
    ++grants_revision;
    return commit(*idx,device);
}
Result add(const Record& record,const Grants& grants,char* out_id,const char* reference){
    Guard guard;if(!admin())return Result::Locked;if(!valid_record(record)||record.kind==Kind::File||!valid_grants(grants))return Result::Invalid;
    record_mirror::Access access(store());if(!access)return Result::Io;Heap<Index> idx;Secret device;if(!idx)return Result::Limit;
    unsigned version=epoch.load();auto rc=load(*idx,device);return rc==Result::Ok?add_locked(*idx,device,record,grants,nullptr,out_id,0,version,reference):rc;
}
Result provision(ToolId caller,const Record& record,char* out_id,const char* reference){
    if(!out_id)return Result::Invalid;out_id[0]=0;
    const auto* tool=tool_catalog_entry(unsigned(caller));
    if(!tool||caller==ToolId::Vault||!tool_policy_enabled(tool->reference)||!valid_record(record))return Result::Invalid;
    if(record.kind==Kind::Wifi){
        char expected[reference_size]{};if(caller!=ToolId::Wifi||!make_reference("wifi","ssid",record.title,expected)||(reference&&strcmp(reference,expected)))return Result::Invalid;
        Grants grants{};strcpy(grants.refs[0],tool->reference);return add(record,grants,out_id);
    }
    if(!valid_named_reference(reference)||record.kind==Kind::File||
       (record.kind!=Kind::Key&&!record.secret[0]&&!record.fields[0].value[0]&&!record.fields[1].value[0]&&!record.fields[2].value[0]))return Result::Invalid;
    Grants grants{};snprintf(grants.refs[0],sizeof(grants.refs[0]),"%s",tool->reference);
    return add(record,grants,out_id,reference);
}
Result update(const char* id,const Record& record,const char* requested){
    Guard guard;if(!admin())return Result::Locked;if(!valid_record(record))return Result::Invalid;record_mirror::Access access(store());if(!access)return Result::Io;
    unsigned version=epoch.load();Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;
    auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=find(*idx,id);if(!item)return Result::Missing;
    if(item->kind!=uint8_t(record.kind)||!record_key(*item,key,device,true))return Result::Invalid;
    populate_wifi(*idx,master.view());
    char reference[reference_size];rc=assign_reference(*idx,item,record,requested,reference);if(rc!=Result::Ok)return rc;
    strcpy(reference_for(*idx,*item),reference);
    char old[id_size];strcpy(old,item->blob);rc=write_record(*item,record,key);
    if(rc==Result::Ok)rc=unchanged(version)?commit(*idx,device):Result::Locked;
    if(rc==Result::Ok)store().remove(blob_path(old).c_str());else if(strcmp(old,item->blob))store().remove(blob_path(item->blob).c_str());
    return rc;
}
Result remove(const char* id){
    Guard guard;if(!admin())return Result::Locked;record_mirror::Access access(store());if(!access)return Result::Io;
    unsigned version=epoch.load();Heap<Index> idx;Secret device;if(!idx)return Result::Limit;
    auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=find(*idx,id);if(!item)return Result::Missing;
    if(item->kind==uint8_t(Kind::Key)&&secure_storage::key_in_use(id))return Result::Denied;
    Item old=*item;auto index=unsigned(item-idx->items);--idx->count;*item=idx->items[idx->count];idx->items[idx->count]=Item{};
    if(index!=idx->count)strcpy(idx->references[index],idx->references[idx->count]);
    memset(idx->references[idx->count],0,reference_size);
    rc=unchanged(version)?commit(*idx,device):Result::Locked;
    if(rc==Result::Ok){store().remove(blob_path(old.blob).c_str());if(old.file[0])store().remove(blob_path(old.file).c_str());}return rc;
}
Result get(ToolId caller,const char* id,Record& out){
    encryption::clear(&out,sizeof(out));Guard guard;auto* e=tool_catalog_entry(static_cast<unsigned>(caller));const char* ref=e?e->reference:"unknown";
    unsigned version=epoch.load();auto request_mode=mode.load();char selected[id_size]{};
    if(hex(id,32))strcpy(selected,id);
    Result rc=Result::Denied;
    if(e&&caller!=ToolId::Vault&&tool_policy_enabled(ref)){
        if(mode.load()==State::Locked)rc=Result::Locked;
        else{record_mirror::Access access(store());Heap<Index> idx;Secret device;if(!access)rc=Result::Io;else if(!idx)rc=Result::Limit;else if((rc=load(*idx,device))==Result::Ok){
            auto* item=resolve(*idx,id);rc=Result::Missing;
            if(item){strcpy(selected,item->id);rc=get_record(*idx,device,ref,item->id,out);}
            else if(wifi_reference(id)&&valid_reference(id)){
                // Read legacy/unassigned WiFi records only through normal ACL checks.
                Heap<Record> candidate;if(!candidate)rc=Result::Limit;
                else for(unsigned i=0;i<idx->count;++i){
                    auto& x=idx->items[i];if(x.kind!=uint8_t(Kind::Wifi)||idx->references[i][0])continue;
                    auto result=get_record(*idx,device,ref,x.id,*candidate);
                    if(result==Result::Locked){rc=result;break;}
                    char expected[reference_size];
                    if(result==Result::Ok&&make_reference("wifi","ssid",candidate->title,expected)&&!strcmp(expected,id)){
                        out=*candidate;strcpy(selected,x.id);rc=Result::Ok;break;
                    }
                }
            }
        }}
    }
    if(rc==Result::Ok&&(epoch.load()!=version||mode.load()==State::Locked||(request_mode==State::Unlocked&&mode.load()!=State::Unlocked)))rc=Result::Locked;
    if(rc==Result::Ok&&!tool_policy_enabled(ref))rc=Result::Denied;
    if(rc!=Result::Ok)encryption::clear(&out,sizeof(out));
    log_access(ref,selected,rc);return rc;
}
Result get_addon_token(const char* repository,char (&out)[513]){
    encryption::clear(out,sizeof(out));Guard guard;Result rc=Result::Denied;char selected[id_size]{};
    const auto version=epoch.load();
    char reference[reference_size]{};
    if(repository&&strlen(repository)<129&&make_reference("addon","github",repository,reference)&&tool_policy_enabled(addon_download_grant)){
        if(!configured())rc=Result::Missing;
        else if(mode.load()==State::Locked)rc=Result::Locked;
        else{
            record_mirror::Access access(store());Heap<Index> idx;Secret device;
            if(!access)rc=Result::Io;
            else if(!idx)rc=Result::Limit;
            else if((rc=load(*idx,device))==Result::Ok){
                auto* item=find_reference(*idx,reference);rc=Result::Missing;
                if(item){
                    strcpy(selected,item->id);rc=Result::Denied;
                    if(item->kind==uint8_t(Kind::Api)&&allowed(item->grants,addon_download_grant)){
                        Heap<Record> record;
                        if(!record)rc=Result::Limit;
                        else if((rc=get_record(*idx,device,addon_download_grant,item->id,*record))==Result::Ok){
                            if(strcmp(record->user,"Authorization")||strcmp(record->detail,repository)||!record->secret[0])rc=Result::Denied;
                            else{
                                for(const unsigned char* c=reinterpret_cast<const unsigned char*>(record->secret);*c;++c)if(*c<=32||*c>=127){rc=Result::Denied;break;}
                                if(rc==Result::Ok)strcpy(out,record->secret);
                            }
                        }
                    }
                }
            }
        }
    }
    if(rc==Result::Ok&&(epoch.load()!=version||mode.load()==State::Locked))rc=Result::Locked;
    if(rc!=Result::Ok)encryption::clear(out,sizeof(out));
    log_access(addon_download_grant,selected,rc);return rc;
}
Result get_http_header(const char* package,const char* tool,const char* origin,
                       const char* header,const char* reference,char (&out)[513]){
    encryption::clear(out,sizeof(out));Guard guard;
    Result rc=Result::Denied;char selected[id_size]{};
    char identity[65];int n=package&&tool?snprintf(identity,sizeof(identity),"%s/%s",package,tool):-1;
    const auto version=epoch.load();
    if(n>0&&n<int(sizeof(identity))&&origin&&header&&reference&&
       !strncmp(reference,"api-header-",11)&&valid_reference(reference)){
        if(mode.load()==State::Locked)rc=Result::Locked;
        else{
            record_mirror::Access access(store());Heap<Index> idx;Secret device;
            if(!access)rc=Result::Io;
            else if(!idx)rc=Result::Limit;
            else if((rc=load(*idx,device))==Result::Ok){
                auto* item=find_reference(*idx,reference);rc=Result::Missing;
                if(item){
                    strcpy(selected,item->id);rc=Result::Denied;
                    // Unlike ordinary built-in reads, unlocked mode never
                    // bypasses the explicit SDK grant or credential binding.
                    if(item->kind==uint8_t(Kind::Api)&&allowed(item->grants,sdk_https_grant)){
                        Heap<Record> record;
                        if(!record)rc=Result::Limit;
                        else if((rc=get_record(*idx,device,sdk_https_grant,item->id,*record))==Result::Ok){
                            if(strcmp(record->user,identity)||strcmp(record->detail,origin)||
                               strcmp(record->title,header)||!record->secret[0])rc=Result::Denied;
                            else strcpy(out,record->secret);
                        }
                    }
                }
            }
        }
    }
    if(rc==Result::Ok&&(epoch.load()!=version||mode.load()==State::Locked))rc=Result::Locked;
    if(rc!=Result::Ok)encryption::clear(out,sizeof(out));
    log_access(n>0&&n<int(sizeof(identity))?identity:sdk_https_grant,selected,rc);return rc;
}
Result read_file(ToolId caller,const char* id,FileConsumer consume,void* context){
    Guard guard;auto* e=tool_catalog_entry(static_cast<unsigned>(caller));const char* ref=e?e->reference:"unknown";
    char selected[id_size]{};if(hex(id,32))strcpy(selected,id);
    auto execute=[&]()->Result{
        if(!e||!tool_policy_enabled(ref)||!consume)return Result::Denied;
        unsigned version=epoch.load();auto current=mode.load();if(current==State::Locked)return Result::Locked;
        record_mirror::Access access(store());if(!access)return Result::Io;
        Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;
        auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=resolve(*idx,id);if(item)strcpy(selected,item->id);
        if(!item||!item->file[0])return Result::Missing;
        bool use_master=current==State::Unlocked&&admin();
        if(!use_master&&!allowed(item->grants,ref))return Result::Denied;
        if(!record_key(*item,key,device,use_master))return Result::Authentication;
        struct Context {FileConsumer consume;void* data;unsigned version;bool master;};
        Context c{consume,context,version,use_master};
        auto writer=[](void* v,const uint8_t* data,size_t n){auto& c=*static_cast<Context*>(v);return epoch.load()==c.version&&mode.load()!=State::Locked&&(!c.master||mode.load()==State::Unlocked)&&c.consume(c.data,data,n);};
        auto result=read_attachment(blob_path(item->file),key.view(),writer,&c);
        if(epoch.load()!=version||mode.load()==State::Locked||(use_master&&mode.load()!=State::Unlocked))return Result::Locked;
        return result==encryption::Result::Ok?Result::Ok:Result::Authentication;
    };
    auto rc=execute();log_access(ref,selected,rc);return rc;
}
Result crypt_stream(ToolId caller,const char* id,bool encrypt,uint64_t size,
    encryption::Read read,void* ri,encryption::Write write,void* wi){
    Guard guard;auto* e=tool_catalog_entry(static_cast<unsigned>(caller));const char* ref=e?e->reference:"unknown";
    char selected[id_size]{};if(hex(id,32))strcpy(selected,id);
    auto execute=[&]()->Result{
        if(!e||!tool_policy_enabled(ref)||(!hex(id,32)&&!valid_reference(id))||!read||!write)return Result::Denied;
        unsigned version=epoch.load();auto current=mode.load();if(current==State::Locked)return Result::Locked;
        record_mirror::Access access(store());if(!access)return Result::Io;
        Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;
        auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;auto* item=resolve(*idx,id);if(item)strcpy(selected,item->id);
        if(!item||item->kind!=uint8_t(Kind::Key))return Result::Missing;
        bool use_master=current==State::Unlocked&&admin();
        if(!use_master&&!allowed(item->grants,ref))return Result::Denied;
        if(!record_key(*item,key,device,use_master))return Result::Authentication;
        uint8_t binary[16];auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
        for(unsigned i=0;i<16;++i)binary[i]=uint8_t(digit(item->id[2*i])*16+digit(item->id[2*i+1]));
        struct Context {encryption::Read read;void* ri;encryption::Write write;void* wi;unsigned epoch;};
        Context c{read,ri,write,wi,version};
        auto r=[](void* v,uint8_t* p,size_t n){auto& c=*static_cast<Context*>(v);return epoch.load()==c.epoch&&c.read(c.ri,p,n);};
        auto w=[](void* v,const uint8_t* p,size_t n){auto& c=*static_cast<Context*>(v);return epoch.load()==c.epoch&&c.write(c.wi,p,n);};
        auto result=encrypt?encryption::encrypt_vault_stream(key.view(),binary,size,r,&c,w,&c):
            encryption::decrypt_vault_stream(key.view(),binary,size,r,&c,w,&c);
        if(epoch.load()!=version||mode.load()==State::Locked)return Result::Locked;
        if(!tool_policy_enabled(ref))return Result::Denied;
        switch(result){case encryption::Result::Ok:return Result::Ok;case encryption::Result::Authentication:return Result::Authentication;case encryption::Result::Invalid:return Result::Invalid;case encryption::Result::NoMemory:return Result::Limit;default:return Result::Io;}
    };
    auto rc=execute();log_access(ref,selected,rc);return rc;
}
Result get_preferred(ToolId caller,const char* prefix,Kind kind,Record& out){
    encryption::clear(&out,sizeof(out));Guard guard;auto* e=tool_catalog_entry(static_cast<unsigned>(caller));const char* ref=e?e->reference:"unknown";
    Result rc=Result::Denied;char selected[id_size]{};
    unsigned version=epoch.load();auto request_mode=mode.load();
    size_t n=prefix?strlen(prefix):0;char probe[reference_size]{};
    if(!n||n>=reference_size-1||prefix[n-1]!='-')return Result::Invalid;
    snprintf(probe,sizeof(probe),"%sx",prefix);if(!valid_reference(probe))return Result::Invalid;
    if(e&&caller!=ToolId::Vault&&tool_policy_enabled(ref)){
        if(mode.load()==State::Locked)rc=Result::Locked;
        else{
            record_mirror::Access access(store());Heap<Index> idx;Secret device;
            if(!access)rc=Result::Io;else if(!idx)rc=Result::Limit;else if((rc=load(*idx,device))==Result::Ok){
                rc=Result::Missing;Heap<Record> candidate;
                if(!candidate)rc=Result::Limit;
                else for(unsigned i=0;i<idx->count;++i){
                    auto& item=idx->items[i];auto* alias=idx->references[i];
                    if(item.kind!=uint8_t(kind)||(*alias?strncmp(alias,prefix,n)!=0:kind!=Kind::Wifi))continue;
                    auto result=get_record(*idx,device,ref,item.id,*candidate);
                    if(result==Result::Locked){rc=result;break;}if(result!=Result::Ok)continue;
                    char legacy[reference_size];
                    if(!*alias&&(!make_reference("wifi","ssid",candidate->title,legacy)||strncmp(legacy,prefix,n)||find_reference(*idx,legacy)))continue;
                    if(!selected[0]||candidate->preferred){out=*candidate;strcpy(selected,item.id);rc=Result::Ok;if(candidate->preferred)break;}
                }
            }
        }
    }
    if(rc==Result::Ok&&(epoch.load()!=version||mode.load()==State::Locked||(request_mode==State::Unlocked&&mode.load()!=State::Unlocked)))rc=Result::Locked;
    if(rc==Result::Ok&&!tool_policy_enabled(ref))rc=Result::Denied;
    if(rc!=Result::Ok)encryption::clear(&out,sizeof(out));
    log_access(ref,selected,rc);return rc;
}
Result wifi_save(const char* ssid,const char* password){return wifi_save(ssid,password,true);}
Result wifi_save(const char* ssid,const char* password,bool replace_existing){
    if(!ssid||!ssid[0]||strlen(ssid)>32||(password&&strlen(password)>63))return Result::Invalid;
    Record r{};r.kind=Kind::Wifi;r.preferred=1;strcpy(r.title,ssid);if(password)strcpy(r.secret,password);
    Grants grants{};strcpy(grants.refs[0],"WiFi");
    // Explicit administrative saves can edit an existing record. Migration
    // must not silently replace credentials already managed by the user.
    Heap<EntryArray> entries;size_t count=0;
    auto rc=entries?list(entries->records,max_records,count):Result::Limit;
    if(rc==Result::Ok){bool found=false;for(size_t i=0;i<count;++i)if(entries->records[i].kind==Kind::Wifi&&!strcmp(entries->records[i].title,ssid)){
        const auto* id=entries->records[i].id;found=true;
        if(replace_existing)rc=update(id,r);
        else{Heap<Record> existing;Grants existing_grants{};rc=existing?read_user(id,*existing):Result::Limit;
            if(rc==Result::Ok){if(strcmp(existing->secret,r.secret))rc=Result::Exists;else{rc=get_grants(id,existing_grants);if(rc==Result::Ok&&!allowed(existing_grants,"WiFi"))rc=Result::Denied;}}}
        break;}
        if(!found){char id[id_size];rc=add(r,grants,id);}}
    encryption::clear(&r,sizeof(r));return rc;
}
size_t audit(Audit* out,size_t capacity){Guard guard;if(!out||!history)return 0;size_t n=std::min(capacity,used);for(size_t i=0;i<n;++i)out[i]=history[(head+history_capacity-1-i)%history_capacity];return n;}
Result import_file(const char* path,const char* title,const Grants& grants,char* out_id,const char* reference){
    Guard guard;if(!admin())return Result::Locked;if(!path||!title||!title[0]||strlen(title)>64||!valid_grants(grants))return Result::Invalid;
    record_mirror::Access access(store(),true);if(!access)return Result::Io;
    Heap<Index> idx;Secret device;if(!idx)return Result::Limit;uint32_t gen=storage_stats().media_generation;unsigned version=epoch.load();
    Record record{};record.kind=Kind::File;strcpy(record.title,title);
    auto rc=load(*idx,device);return rc==Result::Ok?add_locked(*idx,device,record,grants,path,out_id,gen,version,reference):rc;
}
Result export_file(const char* id,const char* path){
    Guard guard;if(!admin())return Result::Locked;record_mirror::Access access(store(),true);if(!access)return Result::Io;
    if(!path||path[0]!='/'||!path[1]||strlen(path)>240||strstr(path,"..")||strchr(path,'\\')||
       !strncmp(path,root,strlen(root))||store().exists(path))return Result::Invalid;
    uint32_t gen=storage_stats().media_generation;unsigned version=epoch.load();
    Heap<Index> idx;Secret device,key;if(!idx)return Result::Limit;auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;
    auto* item=find(*idx,id);if(!item||!item->file[0])return Result::Missing;
    if(!record_key(*item,key,device,true)||!unchanged(version))return Result::Locked;
    auto source=blob_path(item->file);std::string temp=std::string(path)+".part";
    if(store().exists(temp.c_str()))return Result::Exists;
    // Full verification before creating any plaintext file. Second pass
    // verifies each record again and cancels when the Vault is locked.
    if(read_attachment(source,key.view())!=encryption::Result::Ok)return Result::Authentication;
    if(!unchanged(version)||!record_mirror::sd_current(gen))return Result::Locked;
    auto in=store().open(source.c_str(),FILE_READ);auto out=store().open(temp.c_str(),FILE_WRITE);
    struct Context {File* file;uint32_t gen;unsigned version;};
    Context reader{&in,gen,version},writer{&out,gen,version};
    auto read=[](void* v,uint8_t* p,size_t n){auto& c=*static_cast<Context*>(v);return unchanged(c.version)&&record_mirror::sd_current(c.gen)&&c.file->read(p,n)==n;};
    auto write=[](void* v,const uint8_t* p,size_t n){auto& c=*static_cast<Context*>(v);return unchanged(c.version)&&record_mirror::sd_current(c.gen)&&c.file->write(p,n)==n;};
    bool ok=in&&out&&encryption::decrypt_stream(key.view(),in.size(),read,&reader,write,&writer)==encryption::Result::Ok;
    out.flush();out.close();in.close();
    if(ok&&unchanged(version)&&record_mirror::sd_current(gen)&&!store().exists(path))ok=store().rename(temp.c_str(),path);else ok=false;
    if(!ok&&record_mirror::sd_current(gen))store().remove(temp.c_str());
    return ok?Result::Ok:unchanged(version)?Result::Io:Result::Locked;
}
Result backup(const char* name){
    Guard guard;if(!admin())return Result::Locked;if(!valid_name(name))return Result::Invalid;record_mirror::Access access(store(),true);if(!access)return Result::Io;
    uint32_t gen=storage_stats().media_generation;unsigned version=epoch.load();Heap<Index> idx;Secret device;if(!idx)return Result::Limit;auto rc=load(*idx,device);if(rc!=Result::Ok)return rc;
    std::string dir=std::string(backups)+"/"+name;if(store().exists(dir.c_str()))return Result::Exists;
    if((!store().exists(backups)&&!store().mkdir(backups))||!store().mkdir(dir.c_str()))return Result::Io;
    // Portable backup contains only master-wrapped record keys, encrypted
    // ciphertext, and the original passphrase-wrapped master. Publish last.
    for(unsigned i=0;i<idx->count;++i){auto& item=idx->items[i];Secret key;Heap<Record> r;
        if(!unchanged(version)||!r||!record_key(item,key,device,true)||read_record(item,key,*r)!=Result::Ok||
           !copy_cipher(blob_path(item.blob),blob_path(item.blob,dir.c_str()),gen))return Result::Io;
        if(item.file[0]&&(read_attachment(blob_path(item.file),key.view())!=encryption::Result::Ok||
           !copy_cipher(blob_path(item.file),blob_path(item.file,dir.c_str()),gen)))return Result::Io;
        derive_wifi(*idx,item,*r);encryption::clear(item.device,sizeof(item.device));
    }
    if(!unchanged(version)||!write_bytes(dir+"/master.tenc",idx->master,wrap_size))return Result::Io;
    memcpy(idx->magic,"TVAULT2",8);
    return write_cipher(dir+"/catalog.tenc",master.view(),idx.p,sizeof(Index)); // completion marker
}
Result restore(const char* name,const char* passphrase,uint32_t expected){
    Guard guard;if(expected!=UINT32_MAX&&epoch.load()!=expected)return Result::Locked;if(exists.load())return Result::Exists;if(!valid_name(name)||!encryption::valid_key(phrase(passphrase)))return Result::Invalid;
    record_mirror::Access access(store(),true);if(!access)return Result::Io;unsigned version=epoch.load();uint32_t gen=storage_stats().media_generation;
    std::string dir=std::string(backups)+"/"+name;Secret key,device;Heap<Index> idx;if(!idx)return Result::Limit;
    uint8_t wrapped[wrap_size];if(!read_bytes(dir+"/master.tenc",wrapped,sizeof(wrapped)))return Result::Missing;
    if(!unwrap(phrase(passphrase),wrapped,key))return Result::Authentication;
    auto rc=read_index(dir+"/catalog.tenc",key.view(),*idx);
    if(rc!=Result::Ok||!valid_index(*idx)||memcmp(wrapped,idx->master,wrap_size))return Result::Authentication;
    if(store().exists(index_path('0').c_str())||store().exists(index_path('1').c_str()))return Result::Exists;
    if(!device_key(device,true)||(!store().exists(root)&&!store().mkdir(root)))return Result::Io;
    for(unsigned i=0;i<idx->count;++i){auto& item=idx->items[i];Secret rk;Heap<Record> r;if(!r||!unwrap(key.view(),item.master,rk)||read_record(item,rk,*r,dir.c_str())!=Result::Ok)return Result::Authentication;
        derive_wifi(*idx,item,*r);
        auto src=blob_path(item.blob,dir.c_str());if(!new_blob(item.blob)||!copy_cipher(src,blob_path(item.blob),gen))return Result::Io;
        if(item.file[0]){auto source=blob_path(item.file,dir.c_str());if(read_attachment(source,rk.view())!=encryption::Result::Ok||!new_blob(item.file)||!copy_cipher(source,blob_path(item.file),gen))return Result::Io;}
        // Do not reinstate stale or unknown tool permissions from another device.
        item.grants=Grants{};encryption::clear(item.device,sizeof(item.device));
    }
    if(epoch.load()!=version)return Result::Locked;
    rc=commit(*idx,device);if(rc!=Result::Ok)return rc;
    if(!persist_lock(false))return Result::Io;if(epoch.load()==version){master.set(key.view());mode.store(State::Unlocked);if(epoch.load()!=version){if(mode.load()!=State::Locked)mode.store(State::PermittedLock);master.reset();}}return Result::Ok;
}
}

