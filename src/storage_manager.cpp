#include "diagnostic_log.h"
#include "crash_history.h"
#include "task_policy.h"
#include "storage_manager.h"
#include "sd_folders.h"
#include "panel_data.h"
#include "memory_manager.h"
#include <new>
#include <SD.h>
#include <Arduino.h>
#include <Preferences.h>
#include <atomic>
#include <lvgl.h>
#include <src/misc/cache/instance/lv_image_cache.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#include <string>
#include <set>
#include <thread>
#else
#include <esp_heap_caps.h>
#include <ff.h>
#include "sd_drive.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Called after the patched driver releases SPI, including on failed FAT metadata writes.
extern "C" void twatch_local_sd_failure(bool multi,uint8_t detail){
    diaglog::write(unsigned(ToolId::Sd),diaglog::Level::Error,
        multi?diaglog::Event::SdMultiWrite:diaglog::Event::SdSingleWrite,0,detail);
}
#endif

namespace {
constexpr unsigned capacity=12;
constexpr size_t budget=2*1024*1024;
constexpr size_t preference_reserve=8192;
struct Job { char path[96]; void* data; size_t bytes; StorageJobFn fn; bool maintenance; uint32_t generation; bool sensitive; StorageCompletionFn completion; uint32_t queued_at; StoragePriority priority; };
// Queue is task-context only; keep bounded payload descriptors out of radio SRAM.
Job* jobs=nullptr;
unsigned head=0, count=0, local_users=0, usb_io=0;
unsigned preference_streak=0;
bool ejecting=false,ejected=false,mount_requested=false,usb_handover=false;
bool upload_reserved=false;uint32_t upload_generation=0;
bool media=false, suspended=false, usb=false, usb_releasing=false, active=false, remount=false;
size_t in_flight_bytes=0;
StorageStats stats;
StorageUsage usage;
StorageMaintenance maintenance;
std::atomic<bool> recovery_blocked{false},recovery_retry{false};
std::atomic<StorageRisk> recovery_previous{StorageRisk::None},recovery_inflight{StorageRisk::None};
#ifdef TWATCH_SIMULATOR
using Owner=std::thread::id;
Owner caller(){return std::this_thread::get_id();}
#else
using Owner=TaskHandle_t;
Owner caller(){return xTaskGetCurrentTaskHandle();}
#endif
Owner exclusive_owner{};
bool sync_exclusive=false;
Owner active_owner{};
bool save_risk(StorageRisk risk){
    Preferences p;if(!p.begin("sd_recovery",false))return false;
    bool ok=p.putUInt("risk",static_cast<uint32_t>(risk))==sizeof(uint32_t);p.end();return ok;
}
#ifdef TWATCH_SIMULATOR
std::mutex mux;
using Guard=std::lock_guard<std::mutex>;
bool deferred=false, worker=true;
#else
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
struct Guard { explicit Guard(portMUX_TYPE& m):m_(m){portENTER_CRITICAL(&m_);} ~Guard(){portEXIT_CRITICAL(&m_);} portMUX_TYPE& m_; };
TaskHandle_t worker=nullptr;
#endif
// FAT is case-insensitive; a parent path also conflicts with its descendants.
bool paths_conflict(const char* a,const char* b){
    while(*a&&*b){char x=*a++,y=*b++;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return false;}
    return (!*a&&(!*b||*b=='/'))||(!*b&&*a=='/');
}
bool local_allowed(){return media && !ejecting && !ejected && !suspended && !usb && !remount && !maintenance.exclusive&&!sync_exclusive;}
bool idle_handles(){return !count && !active && !local_users && !usb_io && !usb && !sync_exclusive;}
bool idle(){return idle_handles()&&!upload_reserved;}
void record_admission(){
    if(count>stats.peak_pending)stats.peak_pending=count;
    if(in_flight_bytes>stats.peak_bytes)stats.peak_bytes=in_flight_bytes;
}
void notify_worker(){
#ifndef TWATCH_SIMULATOR
    if(worker)xTaskNotifyGive(worker);
#endif
}
bool usage_job(const char*,const void*,size_t);
void release_payload(void* data,size_t bytes,bool sensitive){
    if(sensitive&&data){volatile uint8_t* p=static_cast<volatile uint8_t*>(data);while(bytes--)*p++=0;}
    free(data);
}
bool run_one(){
    Job job; bool execute;
    {
        Guard guard(mux);
        if(!count || active)return false;
        // Never move across a maintenance barrier, an opaque root operation,
        // or a same-path dependency. Force oldest after two overtakes.
        unsigned selected=0;
        if(preference_streak<2&&!jobs[head].maintenance){
            for(unsigned i=1;i<count;++i){
                const auto& candidate=jobs[(head+i)%capacity];
                if(candidate.maintenance)break;
                if(candidate.priority<=jobs[(head+selected)%capacity].priority)continue;
                bool conflict=false;
                for(unsigned j=0;j<i;++j){
                    const auto& earlier=jobs[(head+j)%capacity];
                    // Root jobs have unknown paths; do not reorder across them,
                    // except critical settings writes as in Phase 5.
                    if(paths_conflict(earlier.path,candidate.path)||
                       (!strcmp(earlier.path,"/")&&candidate.priority!=StoragePriority::Critical)||
                       !strcmp(candidate.path,"/")){conflict=true;break;}
                }
                if(!conflict)selected=i;
            }
        }
        if(selected)++stats.priority_advances;
        job=jobs[(head+selected)%capacity];
        const uint32_t wait=millis()-job.queued_at;
        ++stats.timing_samples;stats.total_wait_ms+=wait;if(wait>stats.max_wait_ms)stats.max_wait_ms=wait;
        ++stats.priority_dispatched[static_cast<unsigned>(job.priority)];
        if(selected)++preference_streak;else preference_streak=0;
        for(unsigned i=selected;i>0;--i)jobs[(head+i)%capacity]=jobs[(head+i-1)%capacity];
        head=(head+1)%capacity;--count;active=true;active_owner=caller();
        execute=media && !usb && job.generation==stats.media_generation;
    }
    uint32_t start=millis();
    if(execute)crash_mark(CrashLane::Storage,!strncmp(job.path,"/map",4)?"tool:gps/map":"SD Manager","SD worker","Execute storage job");
    bool ok=execute && job.fn(job.path,job.data,job.bytes);
    release_payload(job.data,job.bytes,job.sensitive);
#ifndef TWATCH_SIMULATOR
    const uint32_t stack_bytes=uxTaskGetStackHighWaterMark(nullptr);
#endif
    {
        Guard guard(mux);
        ok=ok&&media&&job.generation==stats.media_generation;
        in_flight_bytes-=job.bytes;
        if(job.fn==usage_job)usage.pending=false;
        if(job.maintenance){maintenance.success=execute&&ok&&media&&job.generation==stats.media_generation;maintenance.busy=maintenance.exclusive=false;usage.valid=false;}
        if(!execute)++stats.cancelled;
        else if(ok)++stats.completed;
        else ++stats.failed;
        uint32_t elapsed=millis()-start;
        stats.total_job_ms+=elapsed;
        if(elapsed>stats.max_job_ms)stats.max_job_ms=elapsed;
#ifndef TWATCH_SIMULATOR
        if(!stats.min_stack_bytes||stack_bytes<stats.min_stack_bytes)stats.min_stack_bytes=stack_bytes;
        tw_memory::record_stack_headroom(MemoryOwner::Storage,stack_bytes);
#endif
    }
    if(!execute) CALLISTO_LOG(diaglog::Storage, Warning, StorageCancelled);
    else if(!ok) CALLISTO_LOG(diaglog::Storage, Error, StorageJob, millis()-start);
    else CALLISTO_LOG(diaglog::Storage, Debug, StorageJob, millis()-start);
    if(job.completion)job.completion(execute&&ok);
    if(execute)crash_storage_done();
    {Guard guard(mux);active=false;active_owner=Owner{};}
    return true;
}
#ifndef TWATCH_SIMULATOR
void task(void*){
    tw_memory::stack_enter(MemoryOwner::Storage,8192);
    for(;;){
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(250));
        panel_upload_worker_cleanup();
        while(run_one()){panel_upload_worker_cleanup();vTaskDelay(1);}
    }
}
#endif
bool usage_job(const char*,const void*,size_t){
    uint64_t total=SD.totalBytes(),used=SD.usedBytes();
    Guard guard(mux);
    if(media && total){usage.total=total;usage.used=used;usage.valid=true;}
    return total!=0;
}
// Only called with a storage lease, exclusive maintenance, or sole mount ownership.
diaglog::Event ensure_folder(const char* path,bool create_only=false){
    using diaglog::Event;
    const bool existed=SD.exists(path);
    if(create_only&&existed)return Event::MkExists;
#ifdef TWATCH_SIMULATOR
    if(!existed){
        std::string parent(path);
        parent.resize(parent.rfind('/'));
        if(!parent.empty()&&!sim_sd_dirs.count(parent))return Event::MkNoPath;
        if(!SD.mkdir(path))return Event::FolderCreateFailed;
    }
    if(sim_sd_files.count(path))return Event::FolderConflict;
    if(!sim_sd_dirs.count(path))return Event::FolderVerifyFailed;
#else
    if(!existed){
        // VFS mkdir discards the FatFs result. Use the already-mounted SD drive
        // under the same ownership, with no remount or second write attempt.
        const auto drive=SdDriveAccess::drive(SD);
        if(drive>=FF_VOLUMES||drive>9)return Event::MkDrive;
        char qualified[2+255+1];
        if(strlen(path)>255)return Event::MkName;
        qualified[0]=char('0'+drive);
        qualified[1]=':';
        strcpy(qualified+2,path);
        static_assert(FR_DISK_ERR==1 && FR_INVALID_PARAMETER==19,"Check FatFs error numbering");
        const FRESULT result=f_mkdir(qualified);
        if(result!=FR_OK){
            if(result>=FR_DISK_ERR&&result<=FR_INVALID_PARAMETER)
                return Event(unsigned(Event::MkDisk)+unsigned(result)-unsigned(FR_DISK_ERR));
            return Event::FolderCreateFailed;
        }
    }
    auto file=SD.open(path,FILE_READ);
    if(!file)return Event::FolderVerifyFailed;
    const bool directory=file.isDirectory();
    file.close();
    if(!directory)return Event::FolderConflict;
#endif
    return existed?Event::FolderExists:Event::FolderCreated;
}
bool initialize_sd_folders_impl(bool maps_only,sd_folders::Report* output=nullptr){
    using diaglog::Event;
    sd_folders::Report report;
    const uint32_t started=millis();
    for(unsigned id=1;id<=sd_folders::count;++id){
        const char* path=sd_folders::path(id);
        const bool maps=sd_folders::is_maps(path);
        if(maps_only&&!maps)continue;
        const auto before=millis();
        const auto event=ensure_folder(path);
        diaglog::Level level;
        if(event==Event::FolderExists){
            ++report.total.existing;
            if(maps)++report.maps.existing;
            level=diaglog::Level::Debug;
        }else if(event==Event::FolderCreated){
            ++report.total.created;
            if(maps)++report.maps.created;
            level=diaglog::Level::Info;
        }else{
            ++report.total.failed;
            if(maps)++report.maps.failed;
            if(!report.first_failed){
                report.first_failed=uint8_t(id);
                report.reason=diaglog::message(event);
            }
            level=diaglog::Level::Error;
        }
        diaglog::write(unsigned(ToolId::Sd),level,event,millis()-before,uint8_t(id));
    }
    if(output)*output=report;
    if(report.total.failed) CALLISTO_LOG(ToolId::Sd, Error, InitFailed, millis()-started);
    else CALLISTO_LOG(ToolId::Sd, Info, InitComplete, millis()-started);
    return !report.total.failed;
}
bool initialize_sd_folders(){
    StorageAccess access;
    if(!access){CALLISTO_LOG(ToolId::Sd, Warning, InitRejected);return false;}
    return initialize_sd_folders_impl(false);
}
bool ensure_parent(const char* path){
    char dir[96];size_t n=strlen(path);
    if(n>=sizeof(dir))return false;
    memcpy(dir,path,n+1);
    for(char* p=dir+1;*p;++p){
        if(*p!='/')continue;
        *p=0;
        bool ok=SD.exists(dir)||SD.mkdir(dir);
        *p='/';
        if(!ok)return false;
    }
    return true;
}
bool write_file(const char* path,const void* data,size_t bytes,StorageMode mode){
    const uint32_t started=millis();size_t written=0;const auto generation=storage_stats().media_generation;
    auto finish=[&](bool ok){Guard guard(mux);++stats.write_calls;stats.write_bytes+=written;stats.write_elapsed_ms+=uint32_t(millis()-started);if(!ok)++stats.write_failures;return ok;};
    // Common case: the parent already exists. Let FAT open the file
    // directly, and only walk/create the parent chain on failure.
    File file=SD.open(path,mode==StorageMode::Append?FILE_APPEND:FILE_WRITE);
    if(!file){
        if(!ensure_parent(path))return finish(false);
        file=SD.open(path,mode==StorageMode::Append?FILE_APPEND:FILE_WRITE);
        if(!file)return finish(false);
    }
    const auto* p=static_cast<const uint8_t*>(data);
    bool ok=true;
    while(bytes){
        const auto state=storage_stats();if(!state.media||state.media_generation!=generation){ok=false;break;}
        constexpr size_t block=8192;
        size_t n=bytes>block?block:bytes;
        const size_t actual=file.write(p,n);written+=actual;if(actual!=n){ok=false;break;}
        bytes-=n;p+=n;
#ifndef TWATCH_SIMULATOR
        // A large file must not monopolize either core or the shared SPI bus.
        if(bytes)vTaskDelay(1);
#endif
    }
    file.close();return finish(ok);
}
bool replace_file(const char* p,const void* d,size_t n){return write_file(p,d,n,StorageMode::Replace);}
bool append_file(const char* p,const void* d,size_t n){return write_file(p,d,n,StorageMode::Append);}

// Wrap the SDK POSIX driver's file/dir open and close, retaining the original
// handle and all existing read/seek callbacks. A cached image handle also
// prevents host takeover until LVGL closes it.
decltype(lv_fs_drv_t::open_cb) original_open=nullptr;
decltype(lv_fs_drv_t::close_cb) original_close=nullptr;
decltype(lv_fs_drv_t::dir_open_cb) original_dir_open=nullptr;
decltype(lv_fs_drv_t::dir_close_cb) original_dir_close=nullptr;
void* fs_open(lv_fs_drv_t* d,const char* p,lv_fs_mode_t m){
    if(!storage_local_acquire())return nullptr;
    void* f=original_open(d,p,m);
    if(!f)storage_local_release();
    return f;
}
lv_fs_res_t fs_close(lv_fs_drv_t* d,void* f){
    auto r=original_close(d,f);storage_local_release();return r;
}
void* dir_open(lv_fs_drv_t* d,const char* p){
    if(!storage_local_acquire())return nullptr;
    void* f=original_dir_open(d,p);
    if(!f)storage_local_release();
    return f;
}
lv_fs_res_t dir_close(lv_fs_drv_t* d,void* f){
    auto r=original_dir_close(d,f);storage_local_release();return r;
}
}

void storage_recovery_begin(bool abnormal_reset){
    Preferences p;uint32_t saved=0;
    if(p.begin("sd_recovery",true)){saved=p.getUInt("risk",0);p.end();}
    auto risk=saved<=unsigned(StorageRisk::UsbExport)?StorageRisk(saved):StorageRisk::UnknownReset;
    if(abnormal_reset&&risk==StorageRisk::None){
        risk=StorageRisk::UnknownReset;save_risk(risk);
    }
    recovery_previous.store(risk);recovery_blocked.store(risk!=StorageRisk::None);
    recovery_inflight.store(StorageRisk::None);recovery_retry.store(false);
}
bool storage_recovery_blocked(){return recovery_blocked.load();}
const char* storage_recovery_reason(){
    switch(recovery_previous.load()){
        case StorageRisk::Mount:return "SD mount interrupted or failed";
        case StorageRisk::HealthCheck:return "SD read/write test interrupted";
        case StorageRisk::Maintenance:return "SD maintenance interrupted";
        case StorageRisk::BackupCreate:return "Backup creation interrupted";
        case StorageRisk::BackupInspect:return "Backup inspection interrupted";
        case StorageRisk::BackupRestore:return "Configuration restore interrupted";
        case StorageRisk::UsbExport:return "USB SD session or remount interrupted";
        case StorageRisk::UnknownReset:return "Unexpected reset; SD isolated as a precaution";
        default:return "SD recovery inactive";
    }
}
bool storage_recovery_start(StorageRisk risk,bool retry){
    if(risk==StorageRisk::None||risk==StorageRisk::UnknownReset||
       (storage_recovery_blocked()&&!(retry&&risk==StorageRisk::Mount)))return false;
    StorageRisk expected=StorageRisk::None;
    if(!recovery_inflight.compare_exchange_strong(expected,risk))return false;
    if(save_risk(risk))return true;
    recovery_inflight.store(StorageRisk::None);
    if(risk==StorageRisk::Mount){recovery_previous.store(risk);recovery_blocked.store(true);}
    return false; // Never begin a risky operation without a durable guard.
}
bool storage_recovery_start_remount(){
    if(recovery_inflight.load()==StorageRisk::UsbExport)return true;
    return storage_recovery_start(StorageRisk::Mount);
}
void storage_recovery_finish(bool mount_ok){
    auto risk=recovery_inflight.exchange(StorageRisk::None);
    if(risk==StorageRisk::None)return;
    if((risk==StorageRisk::Mount||risk==StorageRisk::UsbExport)&&!mount_ok){
        recovery_previous.store(risk);recovery_blocked.store(true);return;
    }
    // A normal return, even an ordinary I/O error, is not an interrupted job.
    // If NVS cannot clear the marker, the next boot remains conservative.
    if(save_risk(StorageRisk::None)){
        recovery_previous.store(StorageRisk::None);recovery_blocked.store(false);
    }else if(risk==StorageRisk::Mount){
        recovery_previous.store(risk); // still mounted for this session
        recovery_blocked.store(false);
    }
}
bool storage_recovery_request_retry(){
    if(!storage_recovery_blocked()||recovery_inflight.load()!=StorageRisk::None)return false;
    recovery_retry.store(true);return true;
}
bool storage_recovery_take_retry(){return recovery_retry.exchange(false);}

void storage_init(bool present){
    // Startup is single-owner; no allocator is called under the queue lock.
    if(!jobs){
        auto* p=tw_memory::allocate(MemoryOwner::Storage,capacity*sizeof(Job));
        if(p){jobs=static_cast<Job*>(p);for(unsigned i=0;i<capacity;++i)new(jobs+i) Job{};}
    }
    {Guard guard(mux);media=present;suspended=false;++stats.media_generation;}
    if(present){
        CALLISTO_LOG(ToolId::Sd, Info, InitBoot);
        crash_mark(CrashLane::Storage,"SD Manager","SD startup","Initialize SD folders");
        if(!initialize_sd_folders()){Guard guard(mux);++stats.failed;}
        crash_storage_done();
    }
#ifndef TWATCH_SIMULATOR
    if(jobs && !worker && watch_tasks::start_background(task,"sd_worker",8192,nullptr,&worker)!=pdPASS)worker=nullptr;
#endif
}
bool storage_ensure_map_folders(){
    CALLISTO_LOG(ToolId::Sd, Debug, InitMaps);
    StorageAccess access;
    if(!access){CALLISTO_LOG(ToolId::Sd, Warning, InitRejected);return false;}
    return initialize_sd_folders_impl(true);
}
bool storage_visit_directory(const char* path,StorageDirectoryVisitor visitor,void* context){
    if(!path||path[0]!='/'||strlen(path)>255||!visitor)return false;
    StorageAccess access;if(!access)return false;
#ifdef TWATCH_SIMULATOR
    if(!sim::hardware.sd_ready)return false;
    const std::string prefix=std::string(path)+"/";
    bool found=!strcmp(path,"/map")||sim_sd_dirs.count(path);
    std::set<std::string> seen;
    auto add=[&](const std::string& p,bool directory){
        if(p.compare(0,prefix.size(),prefix)||p.size()<=prefix.size())return true;
        found=true;auto rest=p.substr(prefix.size());auto slash=rest.find('/');
        if(slash!=rest.npos){rest.resize(slash);directory=true;}
        return !seen.insert(rest).second||visitor(rest.c_str(),directory,context);
    };
    for(const auto& d:sim_sd_dirs)if(!add(d,true))return found;
    for(const auto& f:sim_sd_files)if(!add(f.first,false))return found;
    return found;
#else
    // Use the already-mounted drive, as in ensure_folder(). FatFs directory
    // enumeration needs no VFS File allocation or open of an unrelated child.
    const auto drive=SdDriveAccess::drive(SD);if(drive>=FF_VOLUMES||drive>9)return false;
    // UTF-8 FILINFO plus the qualified path can be over 1 KiB. Keep both
    // out of the small UI/storage stacks; FatFs owns its internal LFN buffer.
    struct Scratch {char qualified[2+255+1];FF_DIR dir;FILINFO info;};
    auto* mem=storage_allocate(sizeof(Scratch));if(!mem)return false;
    auto* scratch=new(mem) Scratch{};
    scratch->qualified[0]=char('0'+drive);scratch->qualified[1]=':';strcpy(scratch->qualified+2,path);
    if(f_opendir(&scratch->dir,scratch->qualified)!=FR_OK){free(scratch);return false;}
    FRESULT result=FR_OK;
    for(;;){
        result=f_readdir(&scratch->dir,&scratch->info);
        if(result!=FR_OK||!scratch->info.fname[0])break;
        if(!visitor(scratch->info.fname,(scratch->info.fattrib&AM_DIR)!=0,context))break;
    }
    const auto close_result=f_closedir(&scratch->dir);free(scratch);
    return result==FR_OK&&close_result==FR_OK;
#endif
}
bool storage_path_missing(const char* path){
    if(!path||path[0]!='/'||strlen(path)>255)return false;
    StorageAccess access;if(!access)return false;
#ifdef TWATCH_SIMULATOR
    return sim::hardware.sd_ready&&!SD.exists(path);
#else
    const auto drive=SdDriveAccess::drive(SD);if(drive>=FF_VOLUMES||drive>9)return false;
    struct Scratch {char qualified[2+255+1];FILINFO info;};
    auto* mem=storage_allocate(sizeof(Scratch));if(!mem)return false;
    auto* scratch=new(mem) Scratch{};
    scratch->qualified[0]=char('0'+drive);scratch->qualified[1]=':';strcpy(scratch->qualified+2,path);
    const auto result=f_stat(scratch->qualified,&scratch->info);free(scratch);
    return result==FR_NO_FILE||result==FR_NO_PATH;
#endif
}
void* storage_allocate(size_t bytes){
    void* p=nullptr;
    if(bytes&&bytes<=budget){
#ifdef TWATCH_SIMULATOR
        p=malloc(bytes);
#else
        // Small descriptors also prefer PSRAM; never exhaust the radio heap
        // as a fallback for a large or optional storage allocation.
        p=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#endif
    }
    if(!p){Guard guard(mux);++stats.allocation_failures;}
    return p;
}
static bool submit_owned(const char* path,void* data,size_t bytes,StorageJobFn fn,bool checked,uint32_t generation,StorageCompletionFn completion,StoragePriority priority=StoragePriority::Normal,bool sensitive=false){
    bool ok=false;
    void* superseded=nullptr;
    {
        Guard guard(mux);
        bool valid=path && path[0]=='/' && strlen(path)<sizeof(Job::path) && data && bytes && bytes<=budget &&
                   fn && jobs && worker && local_allowed() && !usb_handover && (!checked||stats.media_generation==generation);
        // Keep two slots for settings, and merge pending replacements of
        // the same settings file (e.g. dragging the brightness slider).
        const bool preference=valid && !sensitive && !completion && fn==replace_file && strncmp(path,"/Settings/",10)==0;
        if(preference){
            for(unsigned i=count;i>0;--i){
                Job& j=jobs[(head+i-1)%capacity];
                if(j.maintenance||!strcmp(j.path,"/"))break;
                if(!paths_conflict(j.path,path))continue;
                if(j.fn==fn && j.generation==stats.media_generation && strcmp(j.path,path)==0 && bytes<=budget-in_flight_bytes+j.bytes){
                    superseded=j.data;in_flight_bytes=in_flight_bytes-j.bytes+bytes;
                    j.data=data;j.bytes=bytes;record_admission();++stats.accepted;++stats.coalesced;ok=true;break;
                }
                break; // do not coalesce across an intervening dependent operation
            }
        }
        if(!ok && valid && count<(preference?capacity:capacity-2) &&
           in_flight_bytes+bytes <= (preference?budget:budget-preference_reserve)){
            Job& j=jobs[(head+count)%capacity];
            strcpy(j.path,path);j.data=data;j.bytes=bytes;j.fn=fn;j.maintenance=false;j.generation=stats.media_generation;j.sensitive=sensitive;j.completion=completion;j.queued_at=millis();j.priority=preference?StoragePriority::Critical:priority;
            ++count;in_flight_bytes+=bytes;record_admission();++stats.accepted;ok=true;
        }
        if(!ok)++stats.rejected;
    }
    free(superseded);
    if(!ok){release_payload(data,bytes,sensitive);return false;}
#ifdef TWATCH_SIMULATOR
    if(!deferred)while(run_one()){}
#else
    notify_worker();
#endif
    return true;
}
bool storage_submit_owned(const char* path,void* data,size_t bytes,StorageJobFn fn){
    return submit_owned(path,data,bytes,fn,false,0,nullptr);
}
bool storage_submit_owned_completion(const char* path,void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion,StoragePriority priority){
    return submit_owned(path,data,bytes,fn,true,generation,completion,priority);
}
bool storage_submit_sensitive_completion(const char* path,void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion){
    return submit_owned(path,data,bytes,fn,true,generation,completion,StoragePriority::Background,true);
}
bool storage_submit_sensitive_replace_completion(const char* path,void* data,size_t bytes,uint32_t generation,StorageCompletionFn completion){
    return storage_submit_sensitive_completion(path,data,bytes,replace_file,generation,completion);
}
static bool submit_tracked_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation,bool exclusive,bool sensitive=false,StorageCompletionFn completion=nullptr,bool upload_control=false){
    bool ok=false;
    {
        Guard guard(mux);
        if(data&&bytes&&bytes<=budget&&fn&&jobs&&worker&&local_allowed()&&!usb_handover&&!maintenance.busy&&
           (exclusive?(upload_control?idle_handles():idle()):(count<capacity-2&&in_flight_bytes<=budget-preference_reserve&&bytes<=budget-preference_reserve-in_flight_bytes))&&
           stats.media_generation==expected_generation){
            maintenance.busy=true;maintenance.success=false;maintenance.exclusive=exclusive;
            Job& job=jobs[(head+count)%capacity];strcpy(job.path,"/");job.data=data;job.bytes=bytes;job.fn=fn;job.maintenance=true;job.generation=expected_generation;job.sensitive=sensitive;job.completion=completion;job.queued_at=millis();job.priority=StoragePriority::Normal;
            ++count;in_flight_bytes+=bytes;record_admission();++stats.accepted;ok=true;
        }else ++stats.rejected;
    }
    if(!ok){release_payload(data,bytes,sensitive);return false;}
#ifdef TWATCH_SIMULATOR
    if(!deferred)while(run_one()){}
#else
    notify_worker();
#endif
    return true;
}
bool storage_submit_upload_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion){
    bool ok=false;
    {Guard guard(mux);
        if(data&&bytes&&fn&&jobs&&worker&&local_allowed()&&!usb_handover&&!maintenance.busy&&upload_reserved&&upload_generation==generation&&stats.media_generation==generation&&count<capacity-2&&in_flight_bytes<=budget-preference_reserve&&bytes<=budget-preference_reserve-in_flight_bytes){
            Job& job=jobs[(head+count)%capacity];strcpy(job.path,"/");job.data=data;job.bytes=bytes;job.fn=fn;job.maintenance=false;job.generation=generation;job.sensitive=true;job.completion=completion;job.queued_at=millis();job.priority=StoragePriority::Normal;
            ++count;in_flight_bytes+=bytes;record_admission();++stats.accepted;ok=true;
        }else ++stats.rejected;
    }
    if(!ok){release_payload(data,bytes,true);return false;}
#ifdef TWATCH_SIMULATOR
    if(!deferred)while(run_one()){}
#else
    notify_worker();
#endif
    return true;
}
bool storage_submit_upload_control_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion){
    return submit_tracked_owned(data,bytes,fn,generation,true,true,completion,true);
}
bool storage_submit_sensitive_maintenance_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion){
    return submit_tracked_owned(data,bytes,fn,generation,true,true,completion);
}
bool storage_submit_maintenance_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation){
    return submit_tracked_owned(data,bytes,fn,expected_generation,true);
}
bool storage_submit_sensitive_browser_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion){
    return submit_tracked_owned(data,bytes,fn,generation,false,true,completion);
}
bool storage_submit_browser_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation){
    return submit_tracked_owned(data,bytes,fn,expected_generation,false);
}
StorageMaintenance storage_maintenance_status(){Guard guard(mux);return maintenance;}
const char* storage_create_folder(const char* path){
    if(!path||path[0]!='/'||!path[1])return "Invalid SD folder";
    StorageAccess access;
    if(!access)return "SD unavailable";
    const auto started=millis();
    const auto event=ensure_folder(path,true);
    const bool ok=event==diaglog::Event::FolderCreated;
    // Manual names are private. Only built-in folders have a diagnostic ID.
    diaglog::write(unsigned(ToolId::Sd),ok?diaglog::Level::Info:diaglog::Level::Error,event,millis()-started);
    return ok?nullptr:diaglog::message(event);
}
const char* storage_remove_empty_folder(const char* path){
    if(!path||path[0]!='/'||!path[1]||strlen(path)>255)return "Invalid folder";
    {
        Guard guard(mux);
        if(!maintenance.exclusive||!active||active_owner!=caller()||!media||usb||remount)
            return "SD maintenance unavailable";
    }
    const char* denied="Folder not empty or access denied. Check for hidden entries.";
#ifdef TWATCH_SIMULATOR
    if(!sim_sd_dirs.count(path))return "Folder unavailable";
    const std::string prefix=std::string(path)+"/";
    for(const auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0)return denied;
    for(const auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0)return denied;
    sim_sd_dirs.erase(path);
#else
    // Check type while exclusively owning the mounted card. FatFs refuses
    // non-empty directories, including ones containing hidden entries.
    const auto drive=SdDriveAccess::drive(SD);
    if(drive>=FF_VOLUMES||drive>9)return "SD drive unavailable";
    char qualified[2+255+1];
    snprintf(qualified,sizeof(qualified),"%u:%s",unsigned(drive),path);
    FILINFO info{};
    if(f_stat(qualified,&info)!=FR_OK||!(info.fattrib&AM_DIR))return "Folder unavailable";
    switch(f_unlink(qualified)){
        case FR_OK:break;
        case FR_DENIED:return denied;
        case FR_LOCKED:return "Folder in use (FR_LOCKED)";
        case FR_DISK_ERR:return "SD I/O error removing folder (FR_DISK_ERR)";
        case FR_WRITE_PROTECTED:return "SD write protected";
        default:return "Folder removal failed";
    }
#endif
    return nullptr;
}
bool storage_initialize_folders_exclusive(sd_folders::Report* report){
    bool allowed;
    {Guard guard(mux);allowed=maintenance.exclusive&&active&&media;}
    if(!allowed){CALLISTO_LOG(ToolId::Sd, Warning, InitCancelled);return false;}
    CALLISTO_LOG(ToolId::Sd, Debug, InitWorker);
    return initialize_sd_folders_impl(false,report);
}
bool storage_submit_owned_write(const char* path,void* data,size_t bytes,StorageMode mode){
    return storage_submit_owned(path,data,bytes,mode==StorageMode::Append?append_file:replace_file);
}
bool storage_submit_write(const char* path,const void* data,size_t bytes,StorageMode mode){
    void* copy=data?storage_allocate(bytes):nullptr;
    if(copy)memcpy(copy,data,bytes);
    return storage_submit_owned_write(path,copy,bytes,mode);
}
const char* storage_state_name(StorageState state){
    switch(state){
        case StorageState::Ejecting:return "Preparing to eject";
        case StorageState::Ejected:return "Safely ejected";
        case StorageState::Ready:return "Ready";
        case StorageState::Draining:return "Draining";
        case StorageState::UsbExport:return "USB export";
        case StorageState::UsbRemount:return "USB remount";
        case StorageState::Maintenance:return "Maintenance";
        case StorageState::RecoveryBlocked:return "Recovery blocked";
        default:return "Not mounted";
    }
}
StorageStats storage_stats(){
    Guard guard(mux);auto s=stats;
    s.pending=count;s.active=active;s.queued_bytes=in_flight_bytes;s.local_users=local_users;
    s.upload_reserved=upload_reserved;s.usb_users=usb_io;s.usb_handover_pending=usb_handover;
    s.state=ejecting?StorageState::Ejecting:ejected?StorageState::Ejected:usb?StorageState::UsbExport:remount?StorageState::UsbRemount:
        !media?(recovery_blocked.load()?StorageState::RecoveryBlocked:StorageState::NotMounted):
        suspended?StorageState::Draining:(maintenance.exclusive||sync_exclusive)?StorageState::Maintenance:StorageState::Ready;
    s.media=media;s.usb_owned=usb;s.accepting=local_allowed();s.worker=jobs&&bool(worker);s.maintenance_busy=maintenance.exclusive;
    return s;
}
bool storage_request_usage(){
    {
        Guard guard(mux);
        if(usage.pending)return true;
        if(!local_allowed())return false;
        usage.pending=true;
    }
    void* token=storage_allocate(1);
    if(submit_owned("/",token,1,usage_job,false,0,nullptr,StoragePriority::Background))return true;
    {Guard guard(mux);usage.pending=false;}
    return false;
}
StorageUsage storage_usage(){Guard guard(mux);return usage;}
bool storage_local_acquire(){
    Guard guard(mux);
    const bool owned=sync_exclusive&&exclusive_owner==caller()&&media&&!suspended&&!usb&&!remount;
    const bool worker_owned=active&&active_owner==caller()&&media&&!usb&&!remount&&!ejected;
    if((!local_allowed()||usb_handover)&&!owned&&!worker_owned)return false;++local_users;return true;
}
void storage_local_release(){Guard guard(mux);if(local_users)--local_users;}
bool storage_upload_reserve(uint32_t generation){Guard guard(mux);if(!media||ejecting||ejected||usb||suspended||remount||sync_exclusive||usb_handover||upload_reserved||generation!=stats.media_generation)return false;upload_reserved=true;upload_generation=generation;return true;}
void storage_upload_release(uint32_t generation){Guard guard(mux);if(upload_reserved&&upload_generation==generation)upload_reserved=false;}
bool storage_try_usb_claim(){
    Guard guard(mux);
    if(upload_reserved||!local_allowed() || !idle())return false;
    usb=true;usb_handover=false;usb_releasing=false;usage.valid=false;return true;
}
void storage_usb_release(){
    Guard guard(mux);if(!usb)return;usb_releasing=true;remount=true;if(!usb_io)usb=false;
}
bool storage_usb_acquire(){
    Guard guard(mux);
    if(!usb || usb_releasing || !media)return false;
    ++usb_io;return true;
}
void storage_usb_io_release(){
    Guard guard(mux);if(usb_io)--usb_io;
    if(!usb_io && usb_releasing)usb=false;
}
bool storage_usb_owned(){Guard guard(mux);return usb;}
bool storage_needs_remount(){Guard guard(mux);return remount;}
void storage_media_removed(){
    {Guard guard(mux);if(media){++stats.media_generation;++stats.removals;}/* The upload worker releases its reservation only after closing the old file. */ usb_handover=false;media=false;usage.valid=false;}
    notify_worker();
}
void storage_media_inserted(){
    // The caller completed the hardware mount. Do not admit other tasks
    // until the folder initialization and all FAT startup work are done.
    {Guard guard(mux);media=false;remount=true;++stats.media_generation;}
    // Hardware owner calls this after all persistent handles have drained.
    crash_mark(CrashLane::Storage,"SD Manager","SD remount","Initialize SD folders");
    CALLISTO_LOG(ToolId::Sd, Info, InitRemount);
    if(!initialize_sd_folders_impl(false)){Guard guard(mux);++stats.failed;}
    crash_storage_done();
    {Guard guard(mux);media=true;++stats.mounts;remount=false;ejected=false;ejecting=false;mount_requested=false;}
}
bool storage_upload_cleanup_acquire(uint32_t generation){
    Guard guard(mux);
    // Only the reserved upload cleanup may open FAT during a USB handover.
    if(!upload_reserved||upload_generation!=generation||stats.media_generation!=generation||!media||usb||remount||sync_exclusive||maintenance.exclusive)return false;
    ++local_users;return true;
}
bool storage_exclusive_acquire(){
    Guard guard(mux);if(upload_reserved||usb_handover||!local_allowed()||!idle())return false;
    exclusive_owner=caller();sync_exclusive=true;return true;
}
void storage_exclusive_release(){
    Guard guard(mux);if(sync_exclusive&&exclusive_owner==caller()){sync_exclusive=false;exclusive_owner=Owner{};usage.valid=false;}
}
bool storage_idle(){Guard guard(mux);return idle();}
void storage_suspend(){Guard guard(mux);suspended=true;usb_handover=false;}
void storage_resume(){Guard guard(mux);suspended=false;}
void storage_release_image_cache(){lv_image_cache_drop(nullptr);}
void storage_bind_lvgl(){
    lv_fs_drv_t* d=lv_fs_get_drv('A');
    if(!d || d->open_cb==fs_open)return;
    if(d->open_cb && d->close_cb){
        original_open=d->open_cb;original_close=d->close_cb;
        d->open_cb=fs_open;d->close_cb=fs_close;
    }
    if(d->dir_open_cb && d->dir_close_cb){
        original_dir_open=d->dir_open_cb;original_dir_close=d->dir_close_cb;
        d->dir_open_cb=dir_open;d->dir_close_cb=dir_close;
    }
}
#ifdef TWATCH_SIMULATOR
void storage_sim_defer(bool defer){deferred=defer;}
bool storage_sim_pump(){panel_upload_worker_cleanup();bool ran=run_one();panel_upload_worker_cleanup();return ran;}
#endif

bool storage_request_eject(){
    Guard guard(mux);
    // Refuse active persistent transfers and maintenance, rather than closing
    // another tool's file handle behind its back.
    if(!local_allowed()||usb_handover||upload_reserved||maintenance.busy||!idle())return false;
    ejecting=true;return true;
}
bool storage_eject_ready(){
    Guard guard(mux);return ejecting&&idle()&&!upload_reserved&&!maintenance.busy;
}
void storage_eject_finish(bool success){
    Guard guard(mux);if(!ejecting)return;
    ejecting=false;
    if(success){++stats.ejects;ejected=true;media=false;remount=false;usage.valid=false;++stats.media_generation;}
}
bool storage_request_mount(){
    Guard guard(mux);if(!ejected||mount_requested||!idle())return false;
    mount_requested=true;return true;
}
bool storage_take_mount_request(){
    Guard guard(mux);if(!mount_requested||!idle())return false;
    mount_requested=false;return true;
}

bool storage_begin_usb_handover(){
    Guard guard(mux);if(!local_allowed()||usb_handover||maintenance.busy)return false;
    usb_handover=true;return true;
}
bool storage_usb_handover_pending(){Guard guard(mux);return usb_handover;}
void storage_cancel_usb_handover(){Guard guard(mux);usb_handover=false;}
