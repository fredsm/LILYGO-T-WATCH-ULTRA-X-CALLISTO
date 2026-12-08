#pragma once
#include "internal_flash_gate.h"
#include "storage_manager.h"
#include <FFat.h>
#include <SD.h>
#include <atomic>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>

namespace record_mirror {
// Names in a manifest are relative to the existing filesystem root. The
// authenticated/validated application index is appended LAST by its owner.
#ifdef TWATCH_SIMULATOR
using FileMode=int;
#else
using FileMode=const char*;
#endif
// A bounded list in PSRAM, not hundreds of path allocations in scarce SRAM.
class Paths {
    static constexpr size_t capacity=1024, width=80;
    char (*items_)[width]=nullptr;
    size_t count_=0;
    bool valid_=true;
public:
    Paths()=default;
    Paths(const Paths&)=delete;
    ~Paths(){free(items_);}
    void push_back(const std::string& path){
        if(!items_)items_=static_cast<char(*)[width]>(storage_allocate(capacity*width));
        if(!items_||count_>=capacity||path.size()>=width){valid_=false;return;}
        memcpy(items_[count_++],path.c_str(),path.size()+1);
    }
    bool valid()const{return valid_;}
    size_t size()const{return count_;}
    const char* operator[](size_t i)const{return items_[i];}
    bool contains(const std::string& path)const{for(size_t i=0;i<count_;++i)if(path==items_[i])return true;return false;}
};
class Store {
    const char* const key_;
    const char* const root_;
    std::atomic<int> primary_{-1};
    std::atomic<bool> dirty_{true}, running_{false};
    std::atomic<uint32_t> revision_{0};
    std::atomic<uint32_t> synced_generation_{0}, last_sync_{0};
    std::atomic<bool> failed_{false};
    std::atomic<uint32_t> attempted_at_{0}, attempted_generation_{0};
public:
    Store(const char* key,const char* root):key_(key),root_(root){}
    bool primary();
    bool known()const{return primary_.load()>=0;}
    bool mount() const {return FFat.begin(false,"/fs");}
    bool owns(const char* p) const;
    bool exists(const char* p);
    bool mkdir(const char* p);
    File open(const char* p,FileMode mode=FILE_READ);
    bool remove(const char* p);
    bool rename(const char* from,const char* to);
    bool current(uint32_t generation);
    void changed(){revision_.fetch_add(1);dirty_.store(true);}
    bool request(bool force=false);
    bool run();
    const char* status();
    uint32_t last_sync()const{return last_sync_.load();}
    const char* root()const{return root_;}
    // Called under the shared flash gate (and SD worker lifecycle admission).
    bool (*describe)(Store&,Paths&)=nullptr;
    bool (*managed)(const std::string&)=nullptr;
    void complete(bool ok);
};
Store& vault_store();
Store& wallet_store();
bool sd_current(uint32_t generation);
// All application operations serialize with migration and snapshot publication.
// External imports/exports take an additional SD lifecycle lease.
class Access {
    InternalFlashLease flash_;
    Store& store_;
    bool primary_;
    StorageAccess sd_;
    bool ok_;
public:
    explicit Access(Store& store,bool external=false)
        :store_(store),primary_(store.primary()),sd_(bool(flash_)&&(!primary_||external)),
         ok_(bool(flash_)&&store.known()&&(primary_?store.mount():bool(sd_))&&(!external||bool(sd_))){}
    explicit operator bool()const{return ok_;}
};
struct FlashUsage {uint32_t total,used;};
FlashUsage flash_usage(); // cached by the storage worker, no FAT scan on UI
void tick();
void bind_images();
void authorize_image(const std::string& path); // UI-only, cleared on view exit
}
