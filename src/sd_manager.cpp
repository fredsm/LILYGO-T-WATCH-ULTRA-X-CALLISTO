#include "map_scope.h"
#include "diagnostic_log.h"
#include "sd_manager.h"
#include "storage_manager.h"
#include "sd_folders.h"
#include "record_mirror.h"
#include "tool_policy.h"
#include <SD.h>
#include <Arduino.h>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <memory>
#ifdef TWATCH_SIMULATOR
#include <map>
#else
#include <ff.h>
#include "sd_drive.h"
#endif

namespace {
constexpr unsigned max_path=255,max_name=96;
struct Request {SdAction action;char path[max_path+1],name[max_name+1];unsigned page;uint32_t generation;};
SdView worker_view,view;
bool pending=false,guarded=false,initializing=false;
// One preceding result is sufficient for adjacent-page navigation. Its
// entries are owned by the existing published SdView, not an extra cache.
std::string last_list_path;
unsigned last_list_page=0;
uint32_t last_list_generation=0;
bool valid_name(const std::string& name){
    if(name.empty()||name.size()>max_name||name=="."||name==".."||name.back()=='.'||name.back()==' ')return false;
    for(unsigned char c:name)if(c<32||c==127||strchr("<>:\"/\\|?*",c))return false;
    return true;
}
bool valid_path(const std::string& path){
    if(path.empty()||path.size()>max_path||path[0]!='/')return false;
    if(path=="/")return true;
    size_t pos=1;
    while(pos<path.size()){
        auto end=path.find('/',pos);if(end==path.npos)end=path.size();
        if(!valid_name(path.substr(pos,end-pos)))return false;
        pos=end+1;
    }
    return path.back()!='/';
}
std::string join(const std::string& dir,const std::string& name){return dir=="/"?dir+name:dir+"/"+name;}
bool is_dir(const std::string& path){
#ifdef TWATCH_SIMULATOR
    return path=="/"||sim_sd_dirs.count(path);
#else
    auto f=SD.open(path.c_str(),FILE_READ);bool yes=f&&f.isDirectory();f.close();return yes;
#endif
}
// List metadata without opening each child or reading file contents.
template<class Visitor> bool scan_directory(const std::string& path,uint32_t generation,Visitor add){
    StorageAccess access;if(!access)return false;
    unsigned visited=0;
    auto live=[&](){auto st=storage_stats();return st.media&&st.media_generation==generation;};
    auto visit=[&](const char* name,bool dir,uint64_t size,uint32_t modified){
        if((++visited%64)==0){
            if(!live())return false;
#ifndef TWATCH_SIMULATOR
            delay(1);
#endif
        }
        return add(name,dir,size,modified);
    };
    if(!live())return false;
#ifdef TWATCH_SIMULATOR
    if(!is_dir(path))return false;
    const std::string prefix=path=="/"?path:path+"/";
    for(const auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0&&d.size()>prefix.size()){
        auto n=d.substr(prefix.size());if(n.find('/')==n.npos&&!visit(n.c_str(),true,0,sim_sd_mtime(d)))return false;
    }
    for(const auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0){
        auto n=f.first.substr(prefix.size());if(n.find('/')!=n.npos||n.empty())continue;
        uint64_t size=0;if(f.second)size=f.second->size();else{auto file=SD.open(f.first.c_str(),FILE_READ);if(!file)return false;size=file.size();file.close();}
        if(!visit(n.c_str(),false,size,sim_sd_mtime(f.first)))return false;
    }
#else
    // Use the existing mounted FAT drive and lifecycle lease. This is the
    // same metadata-only enumeration pattern as storage_visit_directory().
    const auto drive=SdDriveAccess::drive(SD);if(drive>=FF_VOLUMES||drive>9)return false;
    struct Scratch {char qualified[2+max_path+1];FF_DIR dir;FILINFO info;};
    auto* mem=storage_allocate(sizeof(Scratch));if(!mem)return false;
    auto* scratch=new(mem) Scratch{};
    scratch->qualified[0]=char('0'+drive);scratch->qualified[1]=':';strcpy(scratch->qualified+2,path.c_str());
    if(f_opendir(&scratch->dir,scratch->qualified)!=FR_OK){free(scratch);return false;}
    bool ok=true;FRESULT result=FR_OK;
    for(;;){
        result=f_readdir(&scratch->dir,&scratch->info);
        if(result!=FR_OK||!scratch->info.fname[0])break;
        const auto& i=scratch->info;
        // FAT modification timestamps compare chronologically as packed
        // date/time, without timezone conversion or RTC dependence.
        const uint32_t modified=i.fdate?(uint32_t(i.fdate)<<16)|i.ftime:0;
        if(!visit(i.fname,(i.fattrib&AM_DIR)!=0,i.fsize,modified)){ok=false;break;}
    }
    const auto closed=f_closedir(&scratch->dir);free(scratch);
    if(!ok||result!=FR_OK||closed!=FR_OK)return false;
#endif
    return live();
}
constexpr unsigned max_display_name=1020; // FAT UTF-8 long name bound
struct Candidate {char name[max_display_name+1];uint64_t size;uint32_t modified;bool directory;};
bool newer(uint32_t a,const char* an,uint32_t b,const char* bn){return a!=b?a>b:strcmp(an,bn)<0;}
// Keep only one page in PSRAM, in a heap of pointers. Scans beyond the
// current page use a strict name/date boundary rather than allocating an
// unbounded directory index. Equal timestamps get a deterministic name order.
bool list(const std::string& path,unsigned page,uint32_t generation){
    std::unique_ptr<Candidate,decltype(&free)> scratch(static_cast<Candidate*>(storage_allocate(sizeof(Candidate)*SD_MANAGER_PAGE_SIZE)),&free);
    if(!scratch){worker_view.message="Not enough memory to sort folder.";return false;}
    Candidate* heap[SD_MANAGER_PAGE_SIZE];
    SdEntry boundary;bool bounded=false,reverse=false;unsigned first=0;
    if(page&&view.success&&!view.entries.empty()&&path==last_list_path&&generation==last_list_generation){
        if(page==last_list_page+1){boundary=view.entries.back();bounded=true;first=page;}
        else if(page+1==last_list_page){boundary=view.entries.front();bounded=true;reverse=true;first=page;}
    }
    // Page zero is always a fresh scan. Nonadjacent requests still get a
    // globally sorted result, with bounded memory and no stored index.
    for(unsigned current=first;;++current){
        unsigned count=0;bool more=false;
        auto before=[&](uint32_t a,const char* an,uint32_t b,const char* bn){return reverse?newer(b,bn,a,an):newer(a,an,b,bn);};
        auto compare=[&](const Candidate* a,const Candidate* b){return before(a->modified,a->name,b->modified,b->name);};
        auto add=[&](const char* name,bool dir,uint64_t size,uint32_t modified){
            if(strlen(name)>max_display_name)return false;
            if(bounded&&!before(boundary.modified,boundary.name.c_str(),modified,name))return true;
            Candidate* candidate;
            if(count==SD_MANAGER_PAGE_SIZE){
                more=true;
                if(!before(modified,name,heap[0]->modified,heap[0]->name))return true;
                std::pop_heap(heap,heap+count,compare);candidate=heap[count-1];
            }else{candidate=scratch.get()+count;heap[count++]=candidate;}
            strcpy(candidate->name,name);candidate->size=size;candidate->directory=dir;candidate->modified=modified;
            std::push_heap(heap,heap+count,compare);return true;
        };
        if(!scan_directory(path,generation,add))return false;
        std::sort_heap(heap,heap+count,compare);
        if(current==page){
            if(reverse)std::reverse(heap,heap+count);
            worker_view.entries.reserve(count);
            for(unsigned i=0;i<count;++i){const auto& e=*heap[i];worker_view.entries.push_back({e.name,e.size,e.directory,e.modified});}
            worker_view.more=reverse?count!=0:more;break;
        }
        if(!more||!count)break; // requested page is beyond the folder's end
        boundary.name=heap[count-1]->name;boundary.modified=heap[count-1]->modified;bounded=true;
    }
    last_list_path=path;last_list_page=page;last_list_generation=generation;
    return true;
}
bool remove_entry(const std::string& path){
    if(!is_dir(path))return SD.remove(path.c_str());
#ifdef TWATCH_SIMULATOR
    const auto prefix=path+"/";
    for(auto& d:sim_sd_dirs)if(d.compare(0,prefix.size(),prefix)==0)return false;
    for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0)return false;
    sim_sd_modified.erase(path);return sim_sd_dirs.erase(path)>0;
#else
    return SD.rmdir(path.c_str()); // deliberately only empty directories
#endif
}
bool rename_entry(const std::string& from,const std::string& to){
    if(SD.exists(to.c_str())||!SD.exists(from.c_str()))return false;
#ifdef TWATCH_SIMULATOR
    if(is_dir(from)){
        // Snapshot names before moving; the simulator is an in-memory FAT fixture.
        std::vector<std::string> dirs,files;
        auto prefix=from+"/";
        for(auto& d:sim_sd_dirs)if(d==from||d.compare(0,prefix.size(),prefix)==0)dirs.push_back(d);
        for(auto& f:sim_sd_files)if(f.first.compare(0,prefix.size(),prefix)==0)files.push_back(f.first);
        for(auto& d:dirs){auto dest=to+d.substr(from.size());sim_sd_dirs.erase(d);sim_sd_dirs.insert(dest);sim_sd_move_mtime(d,dest);}
        for(auto& f:files){auto dest=to+f.substr(from.size());auto data=sim_sd_files[f];sim_sd_files.erase(f);sim_sd_files[dest]=data;sim_sd_move_mtime(f,dest);}
        return true;
    }
#endif
    return SD.rename(from.c_str(),to.c_str());
}
bool format_card(){
#ifdef TWATCH_SIMULATOR
    if(!sim::hardware.sd_ready)return false;
    sim_sd_files.clear();sim_sd_dirs.clear();sim_sd_modified.clear();return true;
#else
    const auto id=SdDriveAccess::drive(SD);
    if(id>=FF_VOLUMES||id>9||!SD.cardSize())return false;
    char drive[]={char('0'+id),':',0};
    FATFS* fs=nullptr;DWORD free_clusters=0;
    if(f_getfree(drive,&free_clusters,&fs)!=FR_OK||!fs)return false;
    auto* work=static_cast<BYTE*>(malloc(8 * FF_MAX_SS));
    if(!work)return false;
    auto result=f_mkfs(drive,FM_FAT32,0,work,8 * FF_MAX_SS);
    free(work);
    const auto mounted=f_mount(fs,drive,1);
    if(mounted!=FR_OK)storage_media_removed(); // main loop safely retries once idle
    return result==FR_OK&&mounted==FR_OK;
#endif
}
bool health_check(){
    constexpr char path[]="/.twatch-sd-check.tmp";
    if(SD.exists(path)){worker_view.message="Test file already exists; remove it manually first.";return false;}
    // FAT + SPI already require substantial stack. Keep the two sectors
    // in PSRAM rather than adding a kilobyte to the SD worker's stack.
    constexpr size_t sector=512;
    auto* buffer=static_cast<uint8_t*>(storage_allocate(sector*2));
    if(!buffer){worker_view.message="Not enough memory for read/write test.";return false;}
    auto* expected=buffer;auto* actual=buffer+sector;
    for(unsigned i=0;i<sector;++i)expected[i]=uint8_t(i^0xa5);
    auto f=SD.open(path,FILE_WRITE);
    using diaglog::Event;
    Event issue=Event::Count;
    if(!f)issue=Event::SdTestOpen;
    else if(f.write(expected,sector)!=sector)issue=Event::SdTestWrite;
    if(f)f.flush();
    f.close();
    if(issue==Event::Count){
        f=SD.open(path,FILE_READ);
        if(!f||f.size()!=sector||f.read(actual,sector)!=sector||memcmp(actual,expected,sector))
            issue=Event::SdTestRead;
        f.close();
    }
    free(buffer);
    if(SD.exists(path)&&!SD.remove(path)){
        if(issue==Event::Count)issue=Event::SdTestCleanup;
        else CALLISTO_LOG(ToolId::Sd, Error, SdTestCleanup);
    }
    const bool ok=issue==Event::Count;
    if(!ok)diaglog::write(unsigned(ToolId::Sd),diaglog::Level::Error,issue);
    worker_view.message=ok?"Read/write verification passed.":diaglog::message(issue);
    return ok;
}
bool benchmark(){
    constexpr char path[]="/.twatch-sd-bench.tmp";
    constexpr size_t block=8192, blocks=128, total=block*blocks, sector=512, random_count=128;
    if(SD.exists(path)){worker_view.message="Benchmark file exists; remove it manually first.";return false;}
    auto* buf=static_cast<uint8_t*>(storage_allocate(block));
    if(!buf){worker_view.message="Not enough PSRAM for benchmark.";return false;}
    const auto generation=storage_stats().media_generation;
    auto live=[&](){auto s=storage_stats();return s.media&&s.media_generation==generation;};
    auto pattern=[](size_t offset){return uint8_t((offset^(offset>>8)^(offset>>16)^0xa5)&255);};
    auto fill=[&](size_t offset){for(size_t i=0;i<block;++i)buf[i]=pattern(offset+i);};
    auto verify=[&](size_t offset,size_t n){for(size_t i=0;i<n;++i)if(buf[i]!=pattern(offset+i))return false;return true;};
    auto yield_block=[](){
#ifndef TWATCH_SIMULATOR
        delay(1);
#endif
    };
    const char* failure=nullptr;
    size_t offset=0;
    auto start=millis();
    auto f=SD.open(path,FILE_WRITE);
    if(!f)failure="open for writing";
    for(size_t i=0;!failure&&i<blocks;++i){
        offset=i*block;
        if(!live()){failure="media changed during write";break;}
        fill(offset);
        const auto n=f.write(buf,block);
        if(n!=block){offset+=n;failure="short write";}
        yield_block();
    }
    if(f)f.flush();
    f.close();
    const uint32_t write_ms=millis()-start;
    start=millis();
    if(!failure){
        offset=0;
        if(!live())failure="media changed after write";
        else{
            f=SD.open(path,FILE_READ);
            if(!f)failure="reopen after write";
            else if(f.size()!=total){offset=f.size();failure="size after close";}
        }
    }
    for(size_t i=0;!failure&&i<blocks;++i){
        offset=i*block;
        if(!live())failure="media changed during read";
        else if(f.read(buf,block)!=block)failure="short sequential read";
        else if(!verify(offset,block))failure="sequential data mismatch";
        yield_block();
    }
    f.close();
    const uint32_t read_ms=millis()-start;
    start=millis();
    if(!failure){
        offset=0;
        if(!live())failure="media changed before random read";
        else {f=SD.open(path,FILE_READ);if(!f)failure="reopen for random read";}
    }
    for(size_t i=0;!failure&&i<random_count;++i){
        offset=((i*137+19)%(total/sector))*sector;
        if(!live())failure="media changed during random read";
        else if(!f.seek(offset))failure="random seek";
        else if(f.read(buf,sector)!=sector)failure="short random read";
        else if(!verify(offset,sector))failure="random data mismatch";
        yield_block();
    }
    f.close();
    const uint32_t random_ms=millis()-start;
    free(buf);
    const bool cleaned=live()&&(!SD.exists(path)||SD.remove(path));
    if(failure){
        char detail[160];
        snprintf(detail,sizeof(detail),"Benchmark failed: %s at byte %lu.%s",failure,(unsigned long)offset,
            cleaned?"":" Temporary file cleanup unconfirmed.");
        worker_view.message=detail;
        return false;
    }
    if(!cleaned){worker_view.message="Benchmark verified, but temporary file cleanup failed.";return false;}
    char result[240];
#ifdef TWATCH_SIMULATOR
    snprintf(result,sizeof(result),"Benchmark verified (simulated; not hardware speed). 1 MiB sequential write/read; 128 random reads.");
#else
    snprintf(result,sizeof(result),"1 MiB verified | Write %lu KiB/s (%lu ms) | Read %lu KiB/s (%lu ms) | Random 512 B: %lu IOPS (%lu ms)",
        (unsigned long)(1024000ul/(write_ms?write_ms:1)),(unsigned long)write_ms,
        (unsigned long)(1024000ul/(read_ms?read_ms:1)),(unsigned long)read_ms,
        (unsigned long)(128000ul/(random_ms?random_ms:1)),(unsigned long)random_ms);
#endif
    worker_view.message=result;return true;
}
bool initialize_folders(bool formatted){
    sd_folders::Report report;
    const bool ok=storage_initialize_folders_exclusive(&report);
    const auto& t=report.total;
    const auto& m=report.maps;
    if(formatted)worker_view.message="FAT32 formatted. ";
    if(!ok&&!t.failed){
        worker_view.message+="Folder initialization cancelled.";
        return false;
    }
    char summary[224];
    snprintf(summary,sizeof(summary),
        "Folders: %u created, %u existing, %u failed.\nMaps: %u created, %u existing, %u failed.",
        t.created,t.existing,t.failed,m.created,m.existing,m.failed);
    worker_view.message+=summary;
    if(report.first_failed){
        worker_view.message+="\n";
        worker_view.message+=report.reason;
        worker_view.message+=": ";
        worker_view.message+=sd_folders::path(report.first_failed);
    }
    return ok;
}
bool execute(const char*,const void* data,size_t bytes){
    if(bytes!=sizeof(Request))return false;
    auto& req=*static_cast<const Request*>(data);
    worker_view=SdView{};
    std::string path=req.path,name=req.name;
    bool ok=false;
    switch(req.action){
        case SdAction::List:ok=list(path,req.page,req.generation);break;
        case SdAction::CreateFile:{
            auto dest=join(path,name);
            if(is_dir(path)&&!SD.exists(dest.c_str())){// Append-create never truncates a file even if another writer
                // creates the same name after the existence check.
                auto f=SD.open(dest.c_str(),FILE_APPEND);ok=bool(f);f.close();}
            break;
        }
        case SdAction::CreateFolder:{
            const auto dest=join(path,name);
            const char* error=storage_create_folder(dest.c_str());
            ok=!error;
            if(error)worker_view.message=error;
            break;
        }
        case SdAction::Rename:{auto slash=path.find_last_of('/');auto dest=join(slash?path.substr(0,slash):"/",name);ok=rename_entry(path,dest);break;}
        case SdAction::Delete:ok=remove_entry(path);break;
        case SdAction::Initialize:ok=initialize_folders(false);break;
        case SdAction::Format:
            ok=format_card();
            if(ok){
                record_mirror::vault_store().changed();
                record_mirror::wallet_store().changed();
                CALLISTO_LOG(ToolId::Sd, Info, InitFormat);
                ok=initialize_folders(true);
            }
            else worker_view.message="Format failed. Check card and mount status.";
            break;
        case SdAction::Check:ok=health_check();break;
        case SdAction::Benchmark:ok=benchmark();break;
    }
    if(ok&&(req.action==SdAction::Rename||req.action==SdAction::Delete||
           req.action==SdAction::CreateFile||req.action==SdAction::CreateFolder))
        maps::notify_map_change(path.c_str());
    // Never scan the FAT allocation table as an implicit part of a write
    // test, rename, delete, or directory listing. Usage is a separate job.
    const auto usage=storage_usage();
    if(usage.valid){worker_view.total=usage.total;worker_view.used=usage.used;}
    worker_view.success=ok;
    if(worker_view.message.empty())worker_view.message=ok?"Completed.":"Operation failed (missing, exists, or not empty).";
    return ok;
}
}
bool sd_manager_start(SdAction action,const std::string& path,const std::string& name,unsigned page,uint32_t expected_generation){
    const bool init=action==SdAction::Initialize;
    if(pending||!tool_policy_enabled("SD Manager")||!valid_path(path)||name.size()>max_name||page>100000){
        if(init) CALLISTO_LOG(ToolId::Sd, Warning, InitRejected);
        return false;
    }
    if((action==SdAction::CreateFile||action==SdAction::CreateFolder||action==SdAction::Rename)&&!valid_name(name))return false;
    if((action==SdAction::Delete||action==SdAction::Rename)&&path=="/")return false;
    if((action==SdAction::CreateFile||action==SdAction::CreateFolder)&&join(path,name).size()>max_path)return false;
    if(action==SdAction::Rename&&join(path.substr(0,path.find_last_of('/')),name).size()>max_path)return false;
    if(expected_generation==UINT32_MAX)expected_generation=storage_stats().media_generation;
    const bool browser=action==SdAction::List||action==SdAction::CreateFile||action==SdAction::CreateFolder;
    if(!browser)storage_release_image_cache();
    auto* req=static_cast<Request*>(storage_allocate(sizeof(Request)));
    if(!req){
        if(init) CALLISTO_LOG(ToolId::Sd, Error, InitAllocation);
        return false;
    }
    *req=Request{};req->action=action;strcpy(req->path,path.c_str());strcpy(req->name,name.c_str());req->page=page;req->generation=expected_generation;
    const bool mutation=action!=SdAction::List;
    if(mutation&&!storage_recovery_start((action==SdAction::Check||action==SdAction::Benchmark)?StorageRisk::HealthCheck:StorageRisk::Maintenance)){
        if(init) CALLISTO_LOG(ToolId::Sd, Warning, InitGuard);
        free(req);return false;
    }
    if(init) CALLISTO_LOG(ToolId::Sd, Debug, InitSubmit);
    guarded=mutation;
    worker_view=SdView{};
    pending=browser?storage_submit_browser_owned(req,sizeof(Request),execute,expected_generation):
        storage_submit_maintenance_owned(req,sizeof(Request),execute,expected_generation);
    initializing=init&&pending;
    if(init&&!pending){
        auto state=storage_stats();
        if(state.active||state.pending||state.local_users||state.upload_reserved||state.maintenance_busy)
            CALLISTO_LOG(ToolId::Sd, Warning, InitBusy);
        else CALLISTO_LOG(ToolId::Sd, Warning, InitRejected);
    }
    if(!pending&&guarded){storage_recovery_finish();guarded=false;}
    return pending;
}
bool sd_manager_busy(){return pending;}
bool sd_manager_poll(){
    if(!pending)return false;
    auto state=storage_maintenance_status();if(state.busy)return false;
    pending=false;if(guarded){storage_recovery_finish();guarded=false;}
    view=std::move(worker_view);
    if(!state.success&&(view.success||view.message.empty())){
        if(initializing) CALLISTO_LOG(ToolId::Sd, Warning, InitCancelled);
        view.message="Card removed or operation cancelled.";
    }
    initializing=false;
    if(state.success) CALLISTO_LOG(ToolId::Sd, Info, SdOperation);
    else CALLISTO_LOG(ToolId::Sd, Error, SdOperation);
    view.success=state.success;
    return true;
}
const SdView& sd_manager_view(){return view;}

