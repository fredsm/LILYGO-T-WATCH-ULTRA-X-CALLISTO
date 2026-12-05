#include "encryption_sd.h"
#include "storage_manager.h"
#include "vault_manager.h"
#include "task_policy.h"
#include <cstdlib>
#include <SD.h>
#include <cstring>
#include <string>
#include <algorithm>
#include <atomic>
#ifndef TWATCH_SIMULATOR
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace encryption {
namespace {
constexpr size_t path_max=240;
bool valid_path(const char* p){
    if(!p||p[0]!='/'||!p[1]||strlen(p)>path_max||p[strlen(p)-1]=='/')return false;
    std::string path(p);
    size_t i=1;
    while(i<path.size()){
        auto e=path.find('/',i);if(e==path.npos)e=path.size();
        auto part=path.substr(i,e-i);
        if(part.empty()||part=="."||part==".."||part.back()=='.'||part.back()==' ')return false;
        for(unsigned char c:part)if(c<32||c==127||strchr("\\:*?\"<>|",c))return false;
        i=e+1;
    }
    return true;
}
bool current(uint32_t gen){auto s=storage_stats();return s.media&&!s.usb_owned&&s.media_generation==gen;}
struct FileIo {File* f;uint32_t gen;};
bool file_read(void* v,uint8_t* p,size_t n){
    auto& io=*static_cast<FileIo*>(v);
    return current(io.gen)&&io.f->read(p,n)==n;
}
bool file_write(void* v,const uint8_t* p,size_t n){
    auto& io=*static_cast<FileIo*>(v);
#ifndef TWATCH_SIMULATOR
    // Allow watchdog/other tasks to run during long file conversions.
    vTaskDelay(1);
#endif
    return current(io.gen)&&io.f->write(p,n)==n;
}
bool regular(File& f){
#ifdef TWATCH_SIMULATOR
    return bool(f);
#else
    return f&&!f.isDirectory();
#endif
}
Result write_new(const char* dest,uint32_t gen,KeyView key,uint64_t n,Read read,void* source,bool decrypt){
    if(!valid_path(dest)||!valid_key(key)||!current(gen)||SD.exists(dest)||(!decrypt&&(!encrypted_size(n)||encrypted_size(n)>UINT32_MAX)))return Result::Invalid;
    const std::string tmp=std::string(dest)+".part";
    if(SD.exists(tmp.c_str()))return Result::Invalid;
    auto out=SD.open(tmp.c_str(),FILE_WRITE);
    if(!out)return Result::Io;
    FileIo writer{&out,gen};
    auto rc=decrypt?decrypt_stream(key,n,read,source,file_write,&writer):encrypt_stream(key,n,read,source,file_write,&writer);
    out.flush();out.close();
    if(rc==Result::Ok&&(!current(gen)||SD.exists(dest)||!SD.rename(tmp.c_str(),dest)))rc=Result::Io;
    if(rc!=Result::Ok&&current(gen))SD.remove(tmp.c_str());
    return rc;
}
Result convert(const char* source,const char* dest,KeyView key,bool decrypt,uint32_t gen){
    if(!valid_path(source)||!valid_path(dest)||!valid_key(key)||!current(gen)||SD.exists(dest))return Result::Invalid;
    auto in=SD.open(source,FILE_READ);
    if(!regular(in)){in.close();return Result::Io;}
    FileIo reader{&in,gen};
    uint64_t n=in.size();
    // Verify the entire container before creating any plaintext output.
    auto rc=decrypt?decrypt_stream(key,n,file_read,&reader,nullptr,nullptr):Result::Ok;
    if(rc==Result::Ok&&(!in.seek(0)||!current(gen)))rc=Result::Io;
    if(rc==Result::Ok)rc=write_new(dest,gen,key,n,file_read,&reader,decrypt);
    in.close();return rc;
}
Result vault_decrypt(const char* source,const char* dest,uint32_t gen){
    StorageAccess access;
    if(!access||!current(gen)||!valid_path(source)||!valid_path(dest)||SD.exists(dest))return Result::Io;
    auto in=SD.open(source,FILE_READ);if(!regular(in)){in.close();return Result::Io;}
    uint8_t header[vault_header_bytes],id[16];
    if(in.read(header,sizeof(header))!=sizeof(header)||!vault_key_id(header,sizeof(header),id)||!in.seek(0)){in.close();return Result::Invalid;}
    char ref[33]{};constexpr char hex[]="0123456789abcdef";
    for(unsigned i=0;i<16;++i){ref[2*i]=hex[id[i]>>4];ref[2*i+1]=hex[id[i]&15];}
    FileIo reader{&in,gen};auto discard=[](void*,const uint8_t*,size_t){return true;};
    auto epoch=vault::session_epoch();
    auto rc=vault::crypt_stream(ToolId::Sd,ref,false,in.size(),file_read,&reader,discard,nullptr);
    auto convert_result=[](vault::Result r){return r==vault::Result::Authentication?Result::Authentication:
        r==vault::Result::Locked||r==vault::Result::Denied||r==vault::Result::Missing?Result::Access:r==vault::Result::Limit?Result::NoMemory:Result::Io;};
    if(rc!=vault::Result::Ok){in.close();return convert_result(rc);}
    if(!current(gen)||epoch!=vault::session_epoch()||!in.seek(0)){in.close();return Result::Access;}
    const std::string tmp=std::string(dest)+".part";
    if(SD.exists(tmp.c_str())){in.close();return Result::Invalid;}
    auto out=SD.open(tmp.c_str(),FILE_WRITE);if(!out){in.close();return Result::Io;}
    FileIo writer{&out,gen};
    rc=vault::crypt_stream(ToolId::Sd,ref,false,in.size(),file_read,&reader,file_write,&writer);
    out.flush();out.close();in.close();
    Result result=rc==vault::Result::Ok?Result::Ok:convert_result(rc);
    if(result==Result::Ok&&(!current(gen)||epoch!=vault::session_epoch()||SD.exists(dest)||!SD.rename(tmp.c_str(),dest)))result=Result::Io;
    if(result!=Result::Ok&&current(gen))SD.remove(tmp.c_str());
    return result;
}
struct Job {char source[path_max+1],dest[path_max+1];uint8_t key[128];size_t length;KeyMode mode;bool decrypt;uint32_t gen;};
bool pending=false;
Result worker_result=Result::Io;
std::atomic<bool> done{false};
void completed(bool ok){if(!ok&&worker_result==Result::Ok)worker_result=Result::Io;done.store(true,std::memory_order_release);}
bool work(const char*,const void* v,size_t n){
    if(n!=sizeof(Job))return false;
    const auto& j=*static_cast<const Job*>(v);
    worker_result=convert(j.source,j.dest,{j.mode,j.key,j.length},j.decrypt,j.gen);
    return worker_result==Result::Ok;
}
void vault_work(void* v){
    auto* j=static_cast<Job*>(v);worker_result=vault_decrypt(j->source,j->dest,j->gen);
    clear(j,sizeof(Job));free(j);done.store(true,std::memory_order_release);
#ifndef TWATCH_SIMULATOR
    vTaskDelete(nullptr);
#endif
}

}
Result write_sd(const char* path,KeyView k,uint64_t n,Read r,void* v){StorageAccess access;if(!access)return Result::Io;return write_new(path,storage_stats().media_generation,k,n,r,v,false);}
Result read_sd(const char* path,KeyView k,Write w,void* v){
    StorageAccess access;if(!access||!valid_path(path))return Result::Io;
    auto f=SD.open(path,FILE_READ);if(!regular(f)){f.close();return Result::Io;}
    FileIo io{&f,storage_stats().media_generation};
    auto rc=decrypt_stream(k,f.size(),file_read,&io,nullptr,nullptr);
    if(rc==Result::Ok&&w)rc=f.seek(0)?decrypt_stream(k,f.size(),file_read,&io,w,v):Result::Io;
    f.close();return rc;
}
Result encrypt_file(const char* a,const char* b,KeyView k){StorageAccess access;return access?convert(a,b,k,false,storage_stats().media_generation):Result::Io;}
Result decrypt_file(const char* a,const char* b,KeyView k){StorageAccess access;return access?convert(a,b,k,true,storage_stats().media_generation):Result::Io;}
bool start_sd_conversion(const char* a,const char* b,KeyView k,bool decrypt,uint32_t gen){
    if(pending||!valid_path(a)||!valid_path(b)||!valid_key(k))return false;
    storage_release_image_cache();
    auto* j=static_cast<Job*>(storage_allocate(sizeof(Job)));if(!j)return false;
    *j=Job{};strcpy(j->source,a);strcpy(j->dest,b);memcpy(j->key,k.data,k.size);
    j->length=k.size;j->mode=k.mode;j->decrypt=decrypt;j->gen=gen;worker_result=Result::Io;done.store(false,std::memory_order_relaxed);
    pending=storage_submit_sensitive_maintenance_owned(j,sizeof(Job),work,gen,completed);
    return pending;
}
bool start_sd_vault_decryption(const char* a,const char* b,uint32_t gen){
    if(pending||!valid_path(a)||!valid_path(b)||!current(gen))return false;
    storage_release_image_cache();
    auto* j=static_cast<Job*>(storage_allocate(sizeof(Job)));if(!j)return false;
    *j=Job{};strcpy(j->source,a);strcpy(j->dest,b);j->gen=gen;
    worker_result=Result::Io;done.store(false,std::memory_order_relaxed);pending=true;
    if(watch_tasks::start_background(vault_work,"vault_export",8192,j)!=pdPASS){
        clear(j,sizeof(Job));free(j);pending=false;return false;
    }
    return true;
}
bool sd_conversion_pending(){return pending;}
bool poll_sd_conversion(Result& rc){
    if(!pending||!done.load(std::memory_order_acquire))return false;
    pending=false;rc=worker_result;return true;
}
}
