#include "manager_service.h"
#include "flash_store.h"
#include "addon_fetch.h"
#include "publisher_crypto.h"
#include "power_manager.h"
#include "event_manager.h"
#include "storage_manager.h"
#include <Preferences.h>
#include <SD.h>
#include <atomic>
#ifndef TWATCH_SIMULATOR
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
namespace twatch::addons {
namespace {
constexpr char default_url[]="https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALMATI/releases/download/addons-latest/repository.twc";
enum class Phase { Idle, Working, Ready };
std::atomic<Phase> phase{Phase::Idle};
Request job;
View view,next;
std::atomic<bool> cancel{false};
std::string candidate_pem; // worker-only; exact reviewed bytes
FirmwareFetch fetch;
void execute(){
    next={};
    Preferences prefs;
    if(!prefs.begin("addon_mgr",false)){next.result=Result::Io;return;}
    struct End{Preferences& p;~End(){p.end();}} end{prefs};
    std::string pem=prefs.getString("publisher","").c_str();
    next.url=prefs.getString("source",default_url).c_str();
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
    if(action==Result::Ok)switch(job.action){
        case Action::Refresh:action=repo.refresh(next.url,cancel);break;
        case Action::Install:action=repo.install(job.package,true,cancel);break;
        case Action::Remove:action=mgr.remove(job.package,true);break;
        case Action::Rollback:action=mgr.rollback(job.package,true);break;
        case Action::SetTool:action=mgr.set_tool(job.package,job.tool,job.enabled,job.grants,true);break;
        default:break;
    }
    next.installed=mgr.installed();next.remote=mgr.discovery();next.result=action;
}
void run(){
    if(phase.load(std::memory_order_acquire)!=Phase::Working)return;
    execute();
    phase.store(Phase::Ready,std::memory_order_release);
}
#ifndef TWATCH_SIMULATOR
void task(void*){run();vTaskDelete(nullptr);}
#endif
}
const View& manager_view(){return view;}
bool manager_busy(){return phase.load(std::memory_order_acquire)!=Phase::Idle;}
bool manager_working(){return phase.load(std::memory_order_acquire)==Phase::Working;}
bool manager_start(Request r){
    if(!ui_task_is_owner()||manager_busy()||power_shutting_down())return false;
    job=std::move(r);cancel.store(false);
    phase.store(Phase::Working,std::memory_order_release);
#ifndef TWATCH_SIMULATOR
    if(xTaskCreate(task,"addon_catalog",12288,nullptr,1,nullptr)!=pdPASS){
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
    view=std::move(next);next={};job={};phase.store(Phase::Idle,std::memory_order_release);return true;
}
#ifdef TWATCH_SIMULATOR
void manager_fixture(std::string url,Bytes b){if(!manager_busy())fetch.fixture(std::move(url),std::move(b));}
#endif
}
