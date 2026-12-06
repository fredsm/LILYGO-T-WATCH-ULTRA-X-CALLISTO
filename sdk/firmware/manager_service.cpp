#include "../../src/task_policy.h"
#include "../../src/memory_manager.h"
#include "manager_service.h"
#include "platform_hooks.h"
#include "vm.h"
#include <cstring>
#include "flash_store.h"
#include "addon_fetch.h"
#include "publisher_crypto.h"
#include "power_manager.h"
#include "event_manager.h"
#include "storage_manager.h"
#include <Preferences.h>
#include <SD.h>
#include <atomic>
#include <algorithm>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
namespace twatch::addons {
namespace {
constexpr char default_url[]="https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/releases/download/addons-latest/repository.twc";
enum class Phase { Idle, Working, Ready };
std::atomic<Phase> phase{Phase::Idle};
Request job;
View view,next;
std::atomic<bool> cancel{false};
bool runtime_busy=false; // UI owner only
std::string candidate_pem; // worker-only; exact reviewed bytes
FirmwareFetch fetch;
constexpr char sd_root[]="/Addons";
constexpr size_t max_sd_packages=32,max_sd_entries=128;
bool sd_filename(std::string_view name){
    if(name.size()<5||name.size()>128||name.front()=='.'||name.substr(name.size()-4)!=".twp")return false;
    for(char c:name)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='.'||c=='-'||c=='_'))return false;
    return name.find("..")==name.npos;
}
Result scan_sd(std::vector<std::string>& out){
    out.clear();StorageAccess lease;if(!lease)return Result::Unavailable;
    size_t visited=0;
    auto add=[&](std::string name)->bool{
        if(++visited>max_sd_entries)return false;
        if(!sd_filename(name))return true;
        if(out.size()>=max_sd_packages)return false;
        out.push_back(std::move(name));return true;
    };
#ifdef TWATCH_SIMULATOR
    if(!sim::hardware.sd_ready)return Result::Unavailable;
    const std::string prefix=std::string(sd_root)+"/";
    for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0){
        auto name=f.first.substr(prefix.size());
        if(name.find('/')==name.npos&&!add(std::move(name))){out.clear();return Result::Limit;}
    }
#else
    auto dir=SD.open(sd_root,FILE_READ);
    if(!dir)return SD.exists(sd_root)?Result::Io:Result::Ok;
    if(!dir.isDirectory())return Result::Invalid;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        std::string name=f.name();auto slash=name.find_last_of('/');if(slash!=name.npos)name.erase(0,slash+1);
        if(!add(f.isDirectory()?std::string{}:std::move(name))){out.clear();return Result::Limit;}
    }
#endif
    std::sort(out.begin(),out.end());return Result::Ok;
}
Result import_sd(Manager& mgr,const std::string& name){
    if(!sd_filename(name))return Result::Invalid;
    Bytes b;
    {
        StorageAccess lease;if(!lease)return Result::Unavailable;
        const auto full=std::string(sd_root)+"/"+name;
        auto f=SD.open(full.c_str(),FILE_READ);if(!f)return Result::NotFound;
#ifndef TWATCH_SIMULATOR
        if(f.isDirectory())return Result::Invalid;
#endif
        const size_t n=f.size();if(!n)return Result::Invalid;if(n>max_archive)return Result::Limit;
#ifndef TWATCH_SIMULATOR
        if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<n+32768)return Result::Limit;
#endif
        b.resize(n);
        for(size_t pos=0;pos<n;){
            if(cancel.load())return Result::Cancelled;
            const size_t step=std::min(size_t(4096),n-pos);
            if(f.read(b.data()+pos,step)!=step)return Result::Io;
            pos+=step;
        }
        f.close();
    }
    if(cancel.load())return Result::Cancelled;
    return mgr.install_direct(b,true);
}
Result import_batch(Manager& mgr,const std::vector<std::string>& names,std::string& detail){
    if(names.empty()||names.size()>max_sd_packages)return Result::Invalid;
    for(size_t i=0;i<names.size();++i)if(!sd_filename(names[i])||
        std::find(names.begin(),names.begin()+i,names[i])!=names.begin()+i)return Result::Invalid;
    unsigned changed=0,same=0,failed=0;Result first=Result::Ok;
    for(auto& name:names){
        if(cancel.load()){first=Result::Cancelled;break;}
        auto before=mgr.installed().generation;
        auto rc=import_sd(mgr,name);
        if(rc==Result::Ok){if(mgr.installed().generation==before)++same;else ++changed;}
        else {++failed;if(first==Result::Ok)first=rc;detail+="\n"+name+": "+message(rc);}
    }
    detail=std::to_string(changed)+" installed/updated, "+std::to_string(same)+" unchanged, "+std::to_string(failed)+" failed"+detail;
    return first;
}
Result open_json(Manager& mgr,const std::string& ref,std::unique_ptr<ui::Launch>& result){
    if(cancel.load())return Result::Cancelled;
    Bytes b;Package pkg;tw_permissions grants=0;
    auto rc=mgr.open(ref,b,pkg,grants);if(rc!=Result::Ok)return rc;
    auto slash=ref.find('/');if(slash==ref.npos)return Result::Invalid;
    auto tool_id=ref.substr(slash+1);
    for(auto& t:pkg.manifest.tools)if(t.id==tool_id){
        if(t.runtime!=Json&&t.runtime!=Lua)return Result::Incompatible;
        auto* f=pkg.find(t.ui);if(!f)return Result::Invalid;
#ifndef TWATCH_SIMULATOR
        if(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<98304)return Result::Limit;
#endif
        auto launch=std::unique_ptr<ui::Launch>(new(std::nothrow) ui::Launch);
        if(!launch)return Result::Limit;
        rc=ui::parse({reinterpret_cast<const char*>(f->data),f->size},launch->document);
        if(rc!=Result::Ok)return rc;
        if(t.runtime==Lua){
            auto* source=pkg.find(t.entry);
            if(!source||!source->size||source->size>lua::max_source||source->data[0]==0x1b||
               std::memchr(source->data,0,source->size))return Result::Invalid;
#ifndef TWATCH_SIMULATOR
            if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<size_t(t.heap_kib)*1024+65536)return Result::Limit;
#endif
            launch->script.assign(reinterpret_cast<const char*>(source->data),source->size);
            launch->heap_kib=t.heap_kib;
        }
        if(cancel.load())return Result::Cancelled;
        launch->package=pkg.manifest.id;launch->tool=t.id;launch->requested=t.requested;launch->granted=grants;launch->https_origins=t.https_origins;
        result=std::move(launch);return Result::Ok;
    }
    return Result::NotFound;
}
void execute(){
    next={};next.action=job.action;
    Preferences prefs;
    if(!prefs.begin("addon_mgr",false)){next.result=Result::Io;return;}
    struct End{Preferences& p;~End(){p.end();}} end{prefs};
    std::string pem=prefs.getString("publisher","").c_str();
    next.url=prefs.getString("source",default_url).c_str();
    // Migrate only the old built-in source, preserving user-selected sources.
    constexpr char legacy_url[]="https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALMATI/releases/download/addons-latest/repository.twc";
    if(next.url==legacy_url){next.url=default_url;if(prefs.putString("source",default_url)!=next.url.size()){next.result=Result::Io;return;}}
    if(!https_url(next.url))next.url=default_url;
    Result action=Result::Ok;
    if(job.action==Action::SetUrl){
        if(!https_url(job.value))action=Result::Invalid;
        else if(prefs.putString("source",job.value.c_str())!=job.value.size())action=Result::Io;
        else next.url=job.value;
    }
    if(job.action==Action::InspectKey){
        candidate_pem.clear();
        if(!pem.empty())action=Result::Conflict;
        else {
            StorageAccess sd;
            if(!sd)action=Result::Unavailable;
            else {
                auto f=SD.open("/Settings/addons-publisher.pem",FILE_READ);
                if(!f)action=Result::NotFound;
                else if(!f.size()||f.size()>512)action=Result::Invalid;
                else{
                    Bytes b(f.size());Digest fingerprint{};
                    if(f.read(b.data(),b.size())!=b.size())action=Result::Io;
                    else {
                        std::string key(b.begin(),b.end());
                        PublisherCrypto c(key);
                        if(key.find('\0')!=key.npos||key.find("PRIVATE KEY")!=key.npos||!c.fingerprint(fingerprint))action=Result::Untrusted;
                        else {candidate_pem=std::move(key);next.candidate=hex(fingerprint);}
                    }
                }
            }
        }
    }
    if(job.action==Action::TrustKey){
        PublisherCrypto c(candidate_pem);Digest fp{};
        if(!pem.empty()||!c.fingerprint(fp)||job.value!=hex(fp))action=Result::Untrusted;
        else if(prefs.putString("publisher",candidate_pem.c_str())!=candidate_pem.size())action=Result::Io;
        else {pem=std::move(candidate_pem);candidate_pem.clear();}
    }
    PublisherCrypto crypto(pem);Digest fp{};
    next.trusted=crypto.fingerprint(fp);
    if(next.trusted)next.fingerprint=hex(fp);
    if(!next.trusted){next.result=action==Result::Ok&&job.action!=Action::InspectKey&&job.action!=Action::SetUrl?Result::Untrusted:action;return;}
    FlashStore store;if(store.status()!=Result::Ok){next.result=store.status();return;}
    Manager mgr(store,crypto);auto rc=mgr.recover();if(rc!=Result::Ok){next.result=rc;return;}
    next.ready=true;
    Repository repo(mgr,fetch);
    const auto before=mgr.installed().generation;
    if(action==Result::Ok)switch(job.action){
        case Action::Refresh:action=repo.refresh(next.url,cancel);break;
        case Action::Install:action=repo.install(job.package,true,cancel);break;
        case Action::OpenJson:
            action=open_json(mgr,job.value,next.launch);
            if(action!=Result::Ok)next.detail="JSON UI could not be opened";
            break;
        case Action::InstallDirect:action=repo.install_direct(job.value,true,cancel);break;
        case Action::ListSd:action=scan_sd(next.sd_packages);break;
        case Action::ImportSd:action=import_sd(mgr,job.value);break;
        case Action::ImportSdBatch:action=import_batch(mgr,job.files,next.detail);break;
        case Action::Remove:action=mgr.remove(job.package,true);break;
        case Action::Rollback:action=mgr.rollback(job.package,true);break;
        case Action::SetTool:action=mgr.set_tool(job.package,job.tool,job.enabled,job.grants,true);break;
        case Action::SetAutoStart:action=mgr.set_auto_start(job.package,job.tool,job.enabled);break;
        default:break;
    }
    if(action==Result::Ok&&(job.action==Action::Install||job.action==Action::InstallDirect||job.action==Action::ImportSd))
        next.detail=before==mgr.installed().generation?"Already installed; no changes":"Package installed/updated";
    next.installed=mgr.installed();next.remote=mgr.discovery();next.result=action;
}
void run(){
    if(phase.load(std::memory_order_acquire)!=Phase::Working)return;
    execute();
    phase.store(Phase::Ready,std::memory_order_release);
}
#ifndef TWATCH_SIMULATOR
void task(void*){tw_memory::stack_enter(MemoryOwner::Catalog,12288);run();tw_memory::stack_leave(MemoryOwner::Catalog,12288);vTaskDelete(nullptr);}
#endif
}
const View& manager_view(){return view;}
bool manager_busy(){return phase.load(std::memory_order_acquire)!=Phase::Idle;}
void manager_cancel(){cancel.store(true);}
void manager_runtime_busy(bool busy){runtime_busy=busy;}
std::unique_ptr<ui::Launch> manager_take_launch(){return std::move(view.launch);}
bool manager_working(){return phase.load(std::memory_order_acquire)==Phase::Working;}
bool manager_start(Request r){
    if(!addon_sdk_enabled()||!ui_task_is_owner()||(runtime_busy&&r.action!=Action::OpenJson&&r.action!=Action::SetAutoStart)||manager_busy()||power_shutting_down())return false;
    job=std::move(r);cancel.store(false);
    phase.store(Phase::Working,std::memory_order_release);
#ifndef TWATCH_SIMULATOR
    if(watch_tasks::start_background(task,"addon_catalog",12288,nullptr)!=pdPASS){
        phase.store(Phase::Idle,std::memory_order_release);return false;
    }
#endif
    return true;
}
bool manager_poll(){
#ifdef TWATCH_SIMULATOR
    if(manager_working())run();
#endif
    if(phase.load(std::memory_order_acquire)!=Phase::Ready)return false;
    if((job.action==Action::ImportSd||job.action==Action::ImportSdBatch)&&next.trusted)
        next.sd_packages=std::move(view.sd_packages);
    if(!next.ready&&view.ready&&next.result==Result::Busy&&
       (job.action==Action::OpenJson||job.action==Action::SetAutoStart)){
        next.installed=std::move(view.installed);next.remote=std::move(view.remote);
        next.ready=view.ready;next.trusted=view.trusted;next.fingerprint=std::move(view.fingerprint);
    }
    view=std::move(next);next={};job={};phase.store(Phase::Idle,std::memory_order_release);return true;
}
#ifdef TWATCH_SIMULATOR
void manager_fixture(std::string url,Bytes b){if(!manager_busy())fetch.fixture(std::move(url),std::move(b));}
#endif
}
