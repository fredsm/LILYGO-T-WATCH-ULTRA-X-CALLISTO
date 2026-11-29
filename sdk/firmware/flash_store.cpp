#include "flash_store.h"
#include <FFat.h>
#include <algorithm>
#ifndef TWATCH_SIMULATOR
#include <esp_heap_caps.h>
#endif
namespace twatch::addons {
namespace {
constexpr char root[]="/Addons";
bool allowed(const std::string& n){
    if(n=="index0.bin"||n=="index1.bin")return true;
    if(n.size()!=70||n[1]!='-'||(n[0]!='p'&&n[0]!='c')||n.substr(66)!=(n[0]=='p'?".twp":".twc"))return false;
    Digest d{};return digest_from_hex(std::string_view(n).substr(2,64),d);
}
std::string full(const std::string& n){return std::string(root)+"/"+n;}
}
FlashStore::FlashStore(){
    if(!lease_){status_=Result::Busy;return;}
    if(!FFat.begin(false,"/fs"))return;
    if(!FFat.exists(root)&&!FFat.mkdir(root)){status_=Result::Io;return;}
#ifdef TWATCH_SIMULATOR
    if(!sim_ffat_dirs.count(root)){status_=Result::Io;return;}
#else
    auto dir=FFat.open(root,FILE_READ);
    if(!dir||!dir.isDirectory()){status_=Result::Io;return;}
#endif
    status_=Result::Ok;
}
Result FlashStore::read(const std::string& n,size_t limit,Bytes& b){
    b.clear();if(status_!=Result::Ok)return status_;
    if(!allowed(n))return Result::Invalid;
    auto p=full(n);if(!FFat.exists(p.c_str()))return Result::NotFound;
    auto f=FFat.open(p.c_str(),FILE_READ);if(!f)return Result::Io;
    auto size=f.size();if(size>limit||size>max_archive)return Result::Limit;
#ifndef TWATCH_SIMULATOR
    // Conservative contiguous allocation guard; physical PSRAM tests remain required.
    if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<size+32768)return Result::Limit;
#endif
    b.resize(size);auto ok=f.read(b.data(),size)==size;f.close();
    if(!ok){b.clear();return Result::Io;}return Result::Ok;
}
Result FlashStore::write(const std::string& n,const Bytes& b){
    if(status_!=Result::Ok)return status_;
    if(!allowed(n)||b.empty()||b.size()>max_archive)return Result::Invalid;
    auto f=FFat.open(full(n).c_str(),FILE_WRITE);if(!f)return Result::Io;
    bool ok=f.write(b.data(),b.size())==b.size();f.flush();f.close();
    return ok?Result::Ok:Result::Io;
}
Result FlashStore::erase(const std::string& n){
    if(status_!=Result::Ok)return status_;
    if(!allowed(n)||n=="index0.bin"||n=="index1.bin")return Result::Invalid;
    auto p=full(n);return !FFat.exists(p.c_str())||FFat.remove(p.c_str())?Result::Ok:Result::Io;
}
Result FlashStore::list(std::vector<ObjectInfo>& out){
    out.clear();if(status_!=Result::Ok)return status_;
    auto append=[&](std::string n,size_t size){
        if(!allowed(n))return true;
        if(out.size()>=96)return false;
        out.push_back({std::move(n),size});return true;
    };
#ifdef TWATCH_SIMULATOR
    const std::string prefix=std::string(root)+"/";
    for(auto& p:sim_ffat_files)if(p.first.compare(0,prefix.size(),prefix)==0)
        if(!append(p.first.substr(prefix.size()),p.second->size()))return Result::Limit;
#else
    auto dir=FFat.open(root,FILE_READ);if(!dir||!dir.isDirectory())return Result::Io;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        if(f.isDirectory())continue;
        std::string n=f.name();auto slash=n.find_last_of('/');if(slash!=n.npos)n.erase(0,slash+1);
        if(!append(std::move(n),f.size()))return Result::Limit;
    }
#endif
    return Result::Ok;
}
size_t FlashStore::free_bytes(){
    if(status_!=Result::Ok)return 0;
#ifdef TWATCH_SIMULATOR
    size_t used=0;for(auto& f:sim_ffat_files)used+=f.second->size();
    constexpr size_t total=9*1024*1024;return used<total?total-used:0;
#else
    const auto total=FFat.totalBytes(),used=FFat.usedBytes();return total>used?total-used:0;
#endif
}
}
