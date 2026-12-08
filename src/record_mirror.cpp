#include "record_mirror.h"
#include "encryption_manager.h"
#include <Preferences.h>
#include <Arduino.h>
#include <lvgl.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <memory>

namespace record_mirror {
namespace {
Store vault("vault","/Vault"),wallet("wallet","/IDWallet");
std::string allowed_image;
std::atomic<uint32_t> flash_total{0},flash_used{0};
void measure(){flash_used.store(FFat.usedBytes());flash_total.store(FFat.totalBytes());}
bool sd_ready(){auto s=storage_stats();return s.media&&!s.usb_owned&&!storage_needs_remount();}
bool dirs(bool flash,const std::string& path){
    for(size_t i=1;(i=path.find('/',i))!=std::string::npos;++i){
        const auto dir=path.substr(0,i);
        if(flash){if(!FFat.exists(dir.c_str())&&!FFat.mkdir(dir.c_str()))return false;}
        else if(!SD.exists(dir.c_str())&&!SD.mkdir(dir.c_str()))return false;
    }
    return true;
}
File open(bool flash,const std::string& path,FileMode mode=FILE_READ){return flash?FFat.open(path.c_str(),mode):SD.open(path.c_str(),mode);}
bool exists(bool flash,const std::string& p){return flash?FFat.exists(p.c_str()):SD.exists(p.c_str());}
bool remove(bool flash,const std::string& p){return !exists(flash,p)||(flash?FFat.remove(p.c_str()):SD.remove(p.c_str()));}
bool rename(bool flash,const std::string& a,const std::string& b){return flash?FFat.rename(a.c_str(),b.c_str()):SD.rename(a.c_str(),b.c_str());}
struct Buffer {
    uint8_t* p=static_cast<uint8_t*>(storage_allocate(8192));
    ~Buffer(){if(p){volatile uint8_t* b=p;for(unsigned i=0;i<8192;++i)b[i]=0;free(p);}}
};
bool equal(bool from,const std::string& a,bool to,const std::string& b,Buffer& buf,uint32_t gen){
    auto x=open(from,a),y=open(to,b);if(!x||!y||x.size()!=y.size())return false;
    size_t left=x.size();while(left){
        size_t n=std::min<size_t>(left,4096);
        if(!sd_current(gen)||x.read(buf.p,n)!=n||y.read(buf.p+4096,n)!=n||memcmp(buf.p,buf.p+4096,n))return false;
        left-=n;
#ifndef TWATCH_SIMULATOR
        if(left)delay(1);
#endif
    }
    return sd_current(gen);
}
// Copy a single file through a verified stage. Never modify the source.
// A failed publication leaves the previous copy or its recovery name intact.
bool mirror_file(bool from,const std::string& path,Buffer& buf,uint32_t gen){
    const bool to=!from;
    if(equal(from,path,to,path,buf,gen))return remove(to,path+".mirror-part")&&remove(to,path+".mirror-old");
    if(!sd_current(gen)||!dirs(to,path))return false;
    const auto tmp=path+".mirror-part",old=path+".mirror-old";
    auto in=open(from,path);if(!in)return false;
    size_t left=in.size();
    if(to){
        uint64_t total=FFat.totalBytes(),used=FFat.usedBytes();
        // Preserve room for layout, API profiles and atomic index updates.
        if(total<used||total-used<uint64_t(left)+256*1024)return false;
    }
    if(!remove(to,tmp))return false;
    auto out=open(to,tmp,FILE_WRITE);bool ok=bool(out);
    while(ok&&left){
        size_t n=std::min<size_t>(left,4096);
        ok=sd_current(gen)&&in.read(buf.p,n)==n&&out.write(buf.p,n)==n;left-=n;
#ifndef TWATCH_SIMULATOR
        if(left)delay(1);
#endif
    }
    out.flush();out.close();in.close();
    if(!ok||!equal(from,path,to,tmp,buf,gen))return false;
    if(!sd_current(gen))return false;
    if(exists(to,path)){
        if(!remove(to,old)||!rename(to,path,old))return false;
    }
    if(!rename(to,tmp,path)){
        if(!exists(to,path)&&exists(to,old))rename(to,old,path);
        return false;
    }
    return remove(to,old)&&sd_current(gen);
}
bool dir_paths(const std::string& dir,Paths& paths,bool (*managed)(const std::string&)){
    auto add=[&](const std::string& path){
        auto base=path;for(const char* suffix:{".mirror-part",".mirror-old",".bak",".tmp",".part"}){
            size_t n=strlen(suffix);if(base.size()>n&&base.compare(base.size()-n,n,suffix)==0)base.resize(base.size()-n);
        }
        if(managed(base))paths.push_back(path);
    };
#ifdef TWATCH_SIMULATOR
    const auto prefix=dir+"/";
    for(const auto& x:sim_sd_files)if(x.first.compare(0,prefix.size(),prefix)==0&&x.first.find('/',prefix.size())==std::string::npos)add(x.first);
    return paths.valid();
#else
    if(!SD.exists(dir.c_str()))return true;
    auto d=SD.open(dir.c_str(),FILE_READ);if(!d||!d.isDirectory())return false;
    for(auto f=d.openNextFile();f;f=d.openNextFile()){
        if(!f.isDirectory()){
            std::string name=f.name();auto slash=name.find_last_of('/');
            if(slash!=std::string::npos)name=name.substr(slash+1);
            add(dir+"/"+name);
            if(!paths.valid())return false;
        }
        f.close();
    }
    return true;
#endif
}
bool mirror_owner(const char* key,std::string& id){
    std::string k=std::string(key)+"id";Preferences p;if(!p.begin("record_store",false))return false;
    id=p.getString(k.c_str(),"").c_str();
    if(id.empty()){
        uint8_t bytes[16];if(!encryption::generate_key(bytes)){p.end();return false;}
        constexpr char hex[]="0123456789abcdef";for(auto b:bytes){id+=hex[b>>4];id+=hex[b&15];}
        if(p.putString(k.c_str(),id.c_str())!=id.size()){p.end();return false;}
    }
    p.end();return id.size()==32;
}
bool owner_write(const std::string& path,const std::string& id){
    if(!dirs(false,path))return false;
    auto f=SD.open(path.c_str(),FILE_WRITE);bool ok=f&&f.write(reinterpret_cast<const uint8_t*>(id.data()),id.size())==id.size();f.flush();f.close();return ok;
}
bool owner_matches(const std::string& path,const std::string& id){
    char buf[32];auto f=SD.open(path.c_str(),FILE_READ);return f&&f.size()==sizeof(buf)&&f.read(reinterpret_cast<uint8_t*>(buf),sizeof(buf))==sizeof(buf)&&!memcmp(buf,id.data(),sizeof(buf));
}
bool work_vault(const char*,const void*,size_t){return vault.run();}
bool work_wallet(const char*,const void*,size_t){return wallet.run();}
void done_vault(bool ok){vault.complete(ok);}
void done_wallet(bool ok){wallet.complete(ok);}
}
Store& vault_store(){return vault;}
Store& wallet_store(){return wallet;}
bool sd_current(uint32_t gen){return sd_ready()&&storage_stats().media_generation==gen;}
bool Store::primary(){
    int value=primary_.load();if(value>=0)return value==1;
    Preferences p;if(!p.begin("record_store",false))return false;
    value=p.getBool(key_,false)?1:0;p.end();int unknown=-1;primary_.compare_exchange_strong(unknown,value);return primary_.load()==1;
}
bool Store::owns(const char* path)const{const size_t n=strlen(root_);return path&&!strncmp(path,root_,n)&&(path[n]==0||path[n]=='/');}
bool Store::exists(const char* p){return primary()&&owns(p)?FFat.exists(p):SD.exists(p);}
bool Store::mkdir(const char* p){return primary()&&owns(p)?FFat.mkdir(p):SD.mkdir(p);}
File Store::open(const char* p,FileMode mode){return primary()&&owns(p)?FFat.open(p,mode):SD.open(p,mode);}
bool Store::remove(const char* p){return primary()&&owns(p)?FFat.remove(p):SD.remove(p);}
bool Store::rename(const char* a,const char* b){return primary()&&owns(a)&&owns(b)?FFat.rename(a,b):SD.rename(a,b);}
bool Store::current(uint32_t gen){return primary()||sd_current(gen);}
bool Store::request(bool force){
    if(force)changed();
    if(!describe||!managed)return false;
    auto s=storage_stats();if(!s.accepting||!s.worker)return false;
    if(!dirty_.load()&&primary()&&synced_generation_.load()==s.media_generation)return false;
    if(!force&&failed_.load()&&attempted_generation_.load()==s.media_generation&&millis()-attempted_at_.load()<15000)return false;
    bool expected=false;if(!running_.compare_exchange_strong(expected,true))return false;
    attempted_at_.store(millis());attempted_generation_.store(s.media_generation);
    bool is_vault=this==&vault;
    if(!storage_submit_sensitive_browser_owned(storage_allocate(1),1,is_vault?work_vault:work_wallet,s.media_generation,is_vault?done_vault:done_wallet)){
        running_.store(false);return false;
    }
    return true;
}
bool Store::run(){
    std::unique_ptr<InternalFlashLease> lease(new(std::nothrow) InternalFlashLease);
    if(!lease||!*lease||!mount())return false;
    measure();
    const uint32_t gen=storage_stats().media_generation;
    if(!sd_current(gen))return false;
    const bool from=primary();if(!known())return false;
    const auto revision=revision_.load();
    Paths paths;if(!describe(*this,paths)||!paths.valid()||!sd_current(gen))return false;
    std::string id;if(!mirror_owner(key_,id))return false;
    const std::string owner=std::string(root_)+"/.mirror-owner";
    Paths old;
    if(!dir_paths(root_,old,managed)||(this==&wallet&&!dir_paths(std::string(root_)+"/cards",old,managed)))return false;
    if(from&&!owner_matches(owner,id)){
        // A new empty SD can receive the mirror, but an unrelated existing
        // database must never be overwritten automatically.
        if(old.size())return false;
        if(SD.exists(owner.c_str()))return false;
    }
    if(!from&&SD.exists(owner.c_str())&&!owner_matches(owner,id))return false;
    // A missing index is not proof that an existing database is empty.
    if(!paths.size())for(size_t i=0;i<old.size();++i)if(managed(old[i]))return false;
    if(from&&!owner_matches(owner,id)&&!owner_write(owner,id))return false;
    if(from)lease.reset(); // do not hold the flash gate across the whole mirror
    Buffer buf;if(!buf.p)return false;
    for(size_t i=0;i<paths.size();++i){
        if(from){lease.reset(new(std::nothrow) InternalFlashLease);if(!lease||!*lease||revision_.load()!=revision)return false;}
        std::string path=paths[i];if(!owns(path.c_str())||!managed(path)||!mirror_file(from,path,buf,gen))return false;
        if(from)lease.reset();
    }
    if(from){lease.reset(new(std::nothrow) InternalFlashLease);if(!lease||!*lease||revision_.load()!=revision)return false;}
    if(!sd_current(gen)||(!owner_matches(owner,id)&&!owner_write(owner,id)))return false;
    if(!from){
        if(this==&wallet&&!paths.size()){
            const std::string empty=std::string(root_)+"/index.csv";
            if(!dirs(true,empty))return false;
            constexpr char header[]="id,name,sensitive,favorite,color\n";
            auto f=FFat.open(empty.c_str(),FILE_WRITE);bool ok=f&&f.print(header)==sizeof(header)-1;f.flush();f.close();if(!ok)return false;
        }
        // Authority changes only after every referenced byte verifies.
        Preferences p;if(!p.begin("record_store",false))return false;
        bool ok=p.putBool(key_,true)!=0;p.end();if(!ok)return false;
        primary_.store(1);
    }else{
        for(size_t i=0;i<old.size();++i){
            std::string path=old[i],base=path;
            for(const auto* suffix:{".mirror-old",".mirror-part",".bak",".tmp",".part"}){
                size_t n=strlen(suffix);if(base.size()>n&&base.compare(base.size()-n,n,suffix)==0)base.resize(base.size()-n);
            }
            if(managed(base)&&(path!=base||!paths.contains(path))){
                if(!sd_current(gen)||!record_mirror::remove(false,path))return false;
            }
        }
    }
    if(!sd_current(gen))return false;
    measure();synced_generation_.store(gen);last_sync_.store(millis());dirty_.store(!from);return true;
}
void Store::complete(bool ok){failed_.store(!ok);running_.store(false);}
const char* Store::status(){
    if(running_.load())return primary()?"Synchronizing SD":"Migrating to internal flash";
    if(!primary())return !known()?"Storage metadata unavailable":failed_.load()?"Migration pending / failed":"SD primary (migration pending)";
    if(!sd_ready())return "Internal flash / SD unavailable";
    if(failed_.load())return "Internal flash / sync failed (retry)";
    if(dirty_.load()||synced_generation_.load()!=storage_stats().media_generation)return "Internal flash / sync pending";
    return "Internal flash / SD up to date";
}
FlashUsage flash_usage(){return {flash_total.load(),flash_used.load()};}
void tick(){
    static uint32_t last=0;static bool first=true;auto now=millis();
    if(!first&&now-last<3000)return;first=false;last=now;
    static bool turn=false;turn=!turn;
    if(turn){if(!vault.request())wallet.request();}else if(!wallet.request())vault.request();
}
// Read-only LVGL drive for wallet images; the internal FAT is never USB-exported.
void authorize_image(const std::string& path){allowed_image=path;}
void bind_images(){
    if(lv_fs_get_drv('I'))return;
    static lv_fs_drv_t driver;lv_fs_drv_init(&driver);driver.letter='I';
    driver.open_cb=[](lv_fs_drv_t*,const char* path,lv_fs_mode_t mode)->void*{
        if(mode!=LV_FS_MODE_RD)return nullptr;
        std::string p=path;if(p.empty()||p[0]!='/')p="/"+p;
        if(allowed_image!="I:"+p||!wallet.primary()||!wallet.owns(p.c_str())||!wallet.managed||!wallet.managed(p)||p.compare(0,16,"/IDWallet/cards/")!=0||p.find(".csv")!=std::string::npos)return nullptr;
        InternalFlashLease lease;if(!lease||!wallet.mount())return nullptr;
        auto f=FFat.open(p.c_str(),FILE_READ);if(!f)return nullptr;
        return new(std::nothrow) File(f);
    };
    driver.close_cb=[](lv_fs_drv_t*,void* p){auto* f=static_cast<File*>(p);f->close();delete f;return LV_FS_RES_OK;};
    driver.read_cb=[](lv_fs_drv_t*,void* p,void* data,uint32_t n,uint32_t* got){auto* f=static_cast<File*>(p);*got=f->read(static_cast<uint8_t*>(data),n);return LV_FS_RES_OK;};
    driver.seek_cb=[](lv_fs_drv_t*,void* p,uint32_t pos,lv_fs_whence_t w){auto* f=static_cast<File*>(p);size_t base=w==LV_FS_SEEK_END?f->size():w==LV_FS_SEEK_CUR?f->position():0;return f->seek(base+pos)?LV_FS_RES_OK:LV_FS_RES_FS_ERR;};
    driver.tell_cb=[](lv_fs_drv_t*,void* p,uint32_t* pos){*pos=static_cast<File*>(p)->position();return LV_FS_RES_OK;};
    lv_fs_drv_register(&driver);
}
}
