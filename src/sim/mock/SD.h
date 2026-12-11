#pragma once
#include "Arduino.h"
#include <map>
#include <set>
#include <memory>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <climits>
// Virtual SD with optional read-only host map fixtures. All writes stay in RAM.
enum {FILE_READ,FILE_WRITE,FILE_APPEND};
inline std::map<std::string,std::shared_ptr<std::string>> sim_sd_files;
inline std::set<std::string> sim_sd_dirs;
inline std::map<std::string,std::filesystem::path> sim_sd_host_files;
// Only create directories under the explicitly selected fixture root.
// Reject symlinks and non-directories in the required tree.
inline bool sim_sd_prepare_root(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(root.empty())return false;
    fs::create_directories(root,ec);if(ec||!fs::is_directory(root,ec)||ec)return false;
    for(const char* relative:{"map","maps","maps/mapsdata","maps/index","maps/index/routing","maps/inbox","maps/cache","maps/savedplaces","maps/routes"}){
        auto p=root/relative;
        auto st=fs::symlink_status(p,ec);
        if(ec==std::errc::no_such_file_or_directory)ec.clear();
        if(ec||fs::is_symlink(st))return false;
        if(!fs::exists(st)){fs::create_directory(p,ec);if(ec)return false;}
        else if(!fs::is_directory(st))return false;
    }
    return true;
}
inline bool sim_sd_host_mount(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(!fs::is_directory(root,ec)||ec)return false;
    std::map<std::string,fs::path> staged;std::set<std::string> dirs;
    // Restrict import to map trees. Never import Vault or other personal files.
    for(const char* top:{"map","maps"}){
        auto folder=root/top;
        auto st=fs::symlink_status(folder,ec);
        if(ec==std::errc::no_such_file_or_directory){ec.clear();continue;}
        if(ec)return false;
        if(!fs::is_directory(st)||fs::is_symlink(st))continue;
        dirs.insert(std::string("/")+top);
        fs::recursive_directory_iterator it(folder,ec),end;
        for(;!ec&&it!=end;it.increment(ec)){
            if(it.depth()>16)return false;
            auto state=it->symlink_status(ec);if(ec)return false;
            if(fs::is_symlink(state)){it.disable_recursion_pending();continue;}
            auto key="/"+it->path().lexically_relative(root).generic_string();
            if(key.size()>240){it.disable_recursion_pending();continue;}
            if(fs::is_directory(state))dirs.insert(key);
            else if(fs::is_regular_file(state))staged.emplace(key,it->path());
            if(staged.size()+dirs.size()>100000)return false;
        }
        if(ec)return false;
    }
    if(staged.empty()&&dirs.empty())return false;
    for(auto& p:staged){sim_sd_host_files[p.first]=p.second;sim_sd_files[p.first]=nullptr;}
    sim_sd_dirs.insert(dirs.begin(),dirs.end());return true;
}
inline bool sim_sd_fail_upload_publish=false;
inline bool sim_sd_fail_vault_index_write=false;
class File {
 std::shared_ptr<std::string> bytes;std::shared_ptr<std::ifstream> host;size_t host_size=0;size_t pos=0;bool writable=false;
 const bool* ready=&sim::hardware.sd_ready;
 bool media_ready()const{return *ready;}
public:
 File()=default;
 File(std::shared_ptr<std::string> b,bool w,bool append=false,const bool* media=&sim::hardware.sd_ready):bytes(b),pos(append?b->size():0),writable(w),ready(media){}
 File(const std::filesystem::path& path){std::error_code ec;auto n=std::filesystem::file_size(path,ec);if(ec||n>std::numeric_limits<size_t>::max())return;auto f=std::make_shared<std::ifstream>(path,std::ios::binary);if(*f){host=f;host_size=size_t(n);}}
 explicit operator bool()const{return media_ready()&&(bool(bytes)||bool(host));}
 size_t size()const{return !media_ready()?0:bytes?bytes->size():host?host_size:0;}
 int available()const{auto n=size();return pos<n?int(std::min(n-pos,size_t(INT_MAX))):0;}
 int read(){uint8_t b;return read(&b,1)==1?b:-1;}
 size_t read(uint8_t* out,size_t n){
  n=std::min(n,size_t(available()));if(!n)return 0;
  if(host){host->clear();host->seekg(static_cast<std::streamoff>(pos));host->read(reinterpret_cast<char*>(out),static_cast<std::streamsize>(n));n=size_t(host->gcount());}
  else std::memcpy(out,bytes->data()+pos,n);
  pos+=n;return n;
 }
 size_t readBytes(char* out,size_t n){return read((uint8_t*)out,n);}
 String readStringUntil(char end){std::string out;int c;while((c=read())>=0&&c!=end)out+=char(c);return out;}
 bool seek(size_t p){if(!*this||p>size())return false;pos=p;return true;}
 size_t position()const{return pos;}
 size_t write(const uint8_t* data,size_t n){if(!media_ready()||!bytes||!writable)return 0;if(pos+n>bytes->size())bytes->resize(pos+n);std::memcpy(bytes->data()+pos,data,n);pos+=n;return n;}
 size_t print(const char* s){return write((const uint8_t*)s,std::strlen(s));}
 size_t println(const char* s){size_t n=print(s);return n+print("\n");}
 template<class... T> int printf(const char* fmt,T... args){int n=std::snprintf(nullptr,0,fmt,args...);if(n<0)return 0;std::vector<char> b(n+1);std::snprintf(b.data(),b.size(),fmt,args...);return int(write((const uint8_t*)b.data(),n));}
 void close(){bytes.reset();host.reset();} void flush(){}
};
struct SimSD {
 bool exists(const char* p){return sim::hardware.sd_ready&&(sim_sd_files.count(p)||sim_sd_dirs.count(p));}
 bool mkdir(const char* p){if(!sim::hardware.sd_ready)return false;sim_sd_dirs.insert(p);return true;}
 File open(const char* p,int mode=FILE_READ){
  if(!sim::hardware.sd_ready)return {};
  auto it=sim_sd_files.find(p);
  if(mode==FILE_READ){
   if(it==sim_sd_files.end())return {};
   if(it->second)return File(it->second,false);
   auto h=sim_sd_host_files.find(p);return h==sim_sd_host_files.end()?File():File(h->second);
  }
  // Never overwrite or append to a host fixture. Use a copied virtual SD for
  // destructive tests; newly created files remain writable in memory.
  if(it!=sim_sd_files.end()&&!it->second)return {};
  auto& b=sim_sd_files[p];if(!b)b=std::make_shared<std::string>();if(mode==FILE_WRITE)b->clear();
  if(sim_sd_fail_vault_index_write&&mode==FILE_WRITE&&(std::string(p)=="/Vault/index0.tenc"||std::string(p)=="/Vault/index1.tenc")){sim_sd_fail_vault_index_write=false;return {};}
  return File(b,true,mode==FILE_APPEND);
 }
 bool remove(const char* p){auto it=sim_sd_files.find(p);return sim::hardware.sd_ready&&it!=sim_sd_files.end()&&it->second&&sim_sd_files.erase(p)>0;}
 bool rename(const char* from,const char* to){if(sim_sd_fail_upload_publish&&std::string(from)=="/Panel/.upload.tmp"){sim_sd_fail_upload_publish=false;return false;}if(!sim::hardware.sd_ready||sim_sd_files.count(to))return false;auto it=sim_sd_files.find(from);if(it==sim_sd_files.end()||!it->second)return false;sim_sd_files[to]=it->second;sim_sd_files.erase(it);return true;}
 uint64_t totalBytes()const{return sim::hardware.sd_ready?32000000000ULL:0;}
 uint64_t usedBytes()const{if(!sim::hardware.sd_ready)return 0;uint64_t n=0;for(const auto& p:sim_sd_files){if(p.second)n+=p.second->size();else{auto h=sim_sd_host_files.find(p.first);if(h!=sim_sd_host_files.end()){std::error_code ec;auto z=std::filesystem::file_size(h->second,ec);if(!ec)n+=z;}}}return n;}
};
inline SimSD SD;
