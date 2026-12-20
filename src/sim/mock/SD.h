#pragma once
#include "../../sd_folders.h"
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
// Optional persistent simulator map state; original map fixtures remain read-only.
enum {FILE_READ,FILE_WRITE,FILE_APPEND,FILE_UPDATE};
inline std::map<std::string,std::shared_ptr<std::string>> sim_sd_files;
inline std::set<std::string> sim_sd_dirs;
// Synthetic modification order for directory-listing tests. Zero means unknown.
inline std::map<std::string,uint32_t> sim_sd_modified;
inline uint32_t sim_sd_revision=0;
inline void sim_sd_touch(const char* path){sim_sd_modified[path]=++sim_sd_revision;}
inline uint32_t sim_sd_mtime(const std::string& path){auto it=sim_sd_modified.find(path);return it==sim_sd_modified.end()?0:it->second;}
inline void sim_sd_move_mtime(const std::string& from,const std::string& to){auto it=sim_sd_modified.find(from);if(it!=sim_sd_modified.end()){auto value=it->second;sim_sd_modified.erase(it);sim_sd_modified[to]=value;}else sim_sd_modified.erase(to);}
inline std::map<std::string,std::filesystem::path> sim_sd_host_files;
inline std::set<std::string> sim_sd_generated;
inline std::filesystem::path sim_sd_root;
// Only map paths are persisted. Use an isolated tree to avoid mutating
// user-supplied originals, including when the root is a copied watch SD.
inline bool sim_sd_map_key(const std::string& key){
    if(key.compare(0,5,"/map/")&&key.compare(0,6,"/maps/"))return false;
    if(key.size()>240||key.find('\\')!=std::string::npos||key.find(':')!=std::string::npos)return false;
    for(size_t start=1;start<key.size();){
        auto end=key.find('/',start);auto part=key.substr(start,end==std::string::npos?end:end-start);
        if(part.empty()||part=="."||part==".."||part.back()=='.'||part.back()==' ')return false;
        if(end==std::string::npos)return true;start=end+1;
    }return false;
}
inline std::filesystem::path sim_sd_generated_path(const std::string& key,bool create_parent=false){
    namespace fs=std::filesystem;
    if(sim_sd_root.empty()||!sim_sd_map_key(key))return {};
    auto path=sim_sd_root/".sim-state"/key.substr(1);
    std::error_code ec;
    // Check each existing component before creating directories or opening.
    auto current=sim_sd_root;auto relative=path.lexically_relative(sim_sd_root);
    for(auto it=relative.begin();it!=relative.end();++it){
        current/=*it;auto st=fs::symlink_status(current,ec);
        if(ec==std::errc::no_such_file_or_directory)ec.clear();
        if(ec||fs::is_symlink(st))return {};
        auto next=it;++next;
        if(next!=relative.end()){
            if(fs::exists(st)&&!fs::is_directory(st))return {};
            if(!fs::exists(st)&&create_parent){fs::create_directory(current,ec);if(ec)return {};}
        }else if(fs::exists(st)&&!fs::is_regular_file(st))return {};
    }
    return path;
}
// Only create directories under the explicitly selected fixture root.
// Reject symlinks and non-directories in the required tree.
inline bool sim_sd_prepare_root(const std::filesystem::path& root){
    namespace fs=std::filesystem;
    std::error_code ec;
    if(root.empty())return false;
    fs::create_directories(root,ec);if(ec||!fs::is_directory(root,ec)||ec)return false;
    // Keep the legacy demo root alongside the same modern tree as the watch.
    for(unsigned id=0;id<=sd_folders::count;++id){
        if(id && !sd_folders::is_maps(sd_folders::path(id)))continue;
        const char* relative=id?sd_folders::path(id)+1:"map";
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
    auto canonical=fs::canonical(root,ec);if(ec)return false;
    // Restore only generated map data from the reserved state tree.
    auto state=canonical/".sim-state";
    auto st=fs::symlink_status(state,ec);
    if(ec==std::errc::no_such_file_or_directory)ec.clear();
    if(ec||fs::is_symlink(st)||(fs::exists(st)&&!fs::is_directory(st)))return false;
    std::map<std::string,fs::path> generated;
    if(fs::exists(st)){
        fs::recursive_directory_iterator it(state,ec),end;
        for(;!ec&&it!=end;it.increment(ec)){
            if(it.depth()>17)return false;
            auto status=it->symlink_status(ec);if(ec)return false;
            if(fs::is_symlink(status)){it.disable_recursion_pending();continue;}
            auto key="/"+it->path().lexically_relative(state).generic_string();
            if(fs::is_regular_file(status)&&sim_sd_map_key(key)){
                // Original inputs always win, even after they were added later.
                if(!staged.count(key))generated.emplace(key,it->path());
            }
            if(generated.size()+staged.size()+dirs.size()>100000)return false;
        }
        if(ec)return false;
    }
    sim_sd_root=canonical;
    for(auto& p:staged){sim_sd_host_files[p.first]=p.second;sim_sd_files[p.first]=nullptr;}
    for(auto& p:generated){
        sim_sd_generated.insert(p.first);sim_sd_host_files[p.first]=p.second;sim_sd_files[p.first]=nullptr;
        auto parent=fs::path(p.first).parent_path();
        while(parent!="/"&&!parent.empty()){dirs.insert(parent.generic_string());parent=parent.parent_path();}
    }
    sim_sd_dirs.insert(dirs.begin(),dirs.end());return true;
}
inline bool sim_sd_fail_upload_publish=false;
inline bool sim_sd_fail_vault_index_write=false;
class File {
 std::shared_ptr<std::string> bytes;std::shared_ptr<std::fstream> host;size_t host_size=0;size_t pos=0;bool writable=false;
 const bool* ready=&sim::hardware.sd_ready;
 bool media_ready()const{return *ready;}
public:
 File()=default;
 File(std::shared_ptr<std::string> b,bool w,bool append=false,const bool* media=&sim::hardware.sd_ready):bytes(b),pos(append?b->size():0),writable(w),ready(media){}
 File(const std::filesystem::path& path,int mode=FILE_READ){
  namespace fs=std::filesystem;
  std::error_code ec;
  if(mode!=FILE_READ&&!fs::exists(path,ec)){if(ec)return;std::ofstream create(path,std::ios::binary);if(!create)return;}
  if(ec)return;
  auto flags=std::ios::binary|std::ios::in;
  if(mode!=FILE_READ)flags|=std::ios::out;
  if(mode==FILE_WRITE)flags|=std::ios::trunc;
  auto f=std::make_shared<std::fstream>(path,flags);if(!*f)return;
  auto n=fs::file_size(path,ec);if(ec||n>std::numeric_limits<size_t>::max())return;
  host=f;host_size=size_t(n);writable=mode!=FILE_READ;pos=mode==FILE_APPEND?host_size:0;
 }
 explicit operator bool()const{return media_ready()&&(bool(bytes)||bool(host));}
 // Directory paths are tracked separately; this mock only opens regular files.
 bool isDirectory()const{return false;}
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
 size_t write(const uint8_t* data,size_t n){
  if(!media_ready()||!writable||n>std::numeric_limits<size_t>::max()-pos)return 0;
  if(host){host->clear();host->seekp(static_cast<std::streamoff>(pos));host->write(reinterpret_cast<const char*>(data),static_cast<std::streamsize>(n));host->flush();if(!*host)return 0;pos+=n;host_size=std::max(host_size,pos);return n;}
  if(!bytes)return 0;if(pos+n>bytes->size())bytes->resize(pos+n);std::memcpy(bytes->data()+pos,data,n);pos+=n;return n;
 }
 size_t print(const char* s){return write((const uint8_t*)s,std::strlen(s));}
 size_t println(const char* s){size_t n=print(s);return n+print("\n");}
 template<class... T> int printf(const char* fmt,T... args){int n=std::snprintf(nullptr,0,fmt,args...);if(n<0)return 0;std::vector<char> b(n+1);std::snprintf(b.data(),b.size(),fmt,args...);return int(write((const uint8_t*)b.data(),n));}
 void close(){flush();bytes.reset();host.reset();} void flush(){if(host&&writable)host->flush();}
};
struct SimSD {
 bool exists(const char* p){return sim::hardware.sd_ready&&(sim_sd_files.count(p)||sim_sd_dirs.count(p));}
 bool mkdir(const char* p){if(!sim::hardware.sd_ready)return false;if(sim_sd_dirs.insert(p).second)sim_sd_touch(p);return true;}
 File open(const char* p,int mode=FILE_READ){
  if(!sim::hardware.sd_ready)return {};
  auto it=sim_sd_files.find(p);
  if(mode==FILE_READ){
   if(it==sim_sd_files.end())return {};
   if(it->second)return File(it->second,false);
   auto h=sim_sd_host_files.find(p);return h==sim_sd_host_files.end()?File():File(h->second);
  }
  if(mode==FILE_UPDATE&&it==sim_sd_files.end())return {};
  if(it!=sim_sd_files.end()&&!it->second&&!sim_sd_generated.count(p))return {};
  if(!sim_sd_root.empty()&&sim_sd_map_key(p)){
   auto path=sim_sd_generated_path(p,true);if(path.empty())return {};
   File file(path,mode);if(!file)return {};
   sim_sd_generated.insert(p);sim_sd_host_files[p]=path;sim_sd_files[p]=nullptr;sim_sd_touch(p);
   auto parent=std::filesystem::path(p).parent_path();while(parent!="/"&&!parent.empty()){sim_sd_dirs.insert(parent.generic_string());parent=parent.parent_path();}return file;
  }
  auto& b=sim_sd_files[p];if(!b)b=std::make_shared<std::string>();if(mode==FILE_WRITE)b->clear();
  if(sim_sd_fail_vault_index_write&&mode==FILE_WRITE&&(std::string(p)=="/Vault/index0.tenc"||std::string(p)=="/Vault/index1.tenc")){sim_sd_fail_vault_index_write=false;return {};}
  sim_sd_touch(p);return File(b,true,mode==FILE_APPEND);
 }
 bool remove(const char* p){
  if(!sim::hardware.sd_ready)return false;
  if(sim_sd_generated.count(p)){
   auto path=sim_sd_generated_path(p);std::error_code ec;if(path.empty()||!std::filesystem::remove(path,ec)||ec)return false;
   sim_sd_generated.erase(p);sim_sd_host_files.erase(p);sim_sd_files.erase(p);sim_sd_modified.erase(p);return true;
  }
  auto it=sim_sd_files.find(p);if(it==sim_sd_files.end()||!it->second)return false;sim_sd_files.erase(it);sim_sd_modified.erase(p);return true;
 }
 bool rename(const char* from,const char* to){if(sim_sd_fail_upload_publish&&std::string(from)=="/Panel/.upload.tmp"){sim_sd_fail_upload_publish=false;return false;}if(!sim::hardware.sd_ready||sim_sd_files.count(to))return false;
 if(sim_sd_generated.count(from)){
  auto a=sim_sd_generated_path(from),b=sim_sd_generated_path(to,true);std::error_code ec;
  if(a.empty()||b.empty()||std::filesystem::exists(b,ec)||ec)return false;
  std::filesystem::rename(a,b,ec);if(ec)return false;
  sim_sd_generated.erase(from);sim_sd_host_files.erase(from);sim_sd_files.erase(from);
  sim_sd_generated.insert(to);sim_sd_host_files[to]=b;sim_sd_files[to]=nullptr;sim_sd_move_mtime(from,to);return true;
 }
 auto it=sim_sd_files.find(from);if(it==sim_sd_files.end()||!it->second)return false;sim_sd_files[to]=it->second;sim_sd_files.erase(it);sim_sd_move_mtime(from,to);return true;}
 uint64_t totalBytes()const{return sim::hardware.sd_ready?32000000000ULL:0;}
 uint64_t usedBytes()const{if(!sim::hardware.sd_ready)return 0;uint64_t n=0;for(const auto& p:sim_sd_files){if(p.second)n+=p.second->size();else{auto h=sim_sd_host_files.find(p.first);if(h!=sim_sd_host_files.end()){std::error_code ec;auto z=std::filesystem::file_size(h->second,ec);if(!ec)n+=z;}}}return n;}
};
inline SimSD SD;
