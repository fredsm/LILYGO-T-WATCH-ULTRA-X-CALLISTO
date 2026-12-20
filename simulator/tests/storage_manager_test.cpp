#include "../../src/storage_manager.h"
#include "../../src/usb_sd_host_access.h"
#include "../../src/usb_sd_transfer.h"
#include "../../src/memory_manager.h"
#include "../../src/storage_text.h"
#include "mock/SD.h"
#include <cstdio>
#include <cstring>
#include <lvgl.h>
namespace sim {void initialize_filesystem();}
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
int main(){
    sim::hardware.sd_ready=true;
    storage_init(true);storage_sim_defer(true);
    CHECK(tw_memory::stats(MemoryOwner::Storage).bytes>0);
    CHECK(SD.exists("/Layouts")&&SD.exists("/Settings")&&SD.exists("/Addons"));
    CHECK(SD.exists("/Meshtastic/Messages")&&SD.exists("/Screenshots")&&SD.exists("/Recordings"));
    CHECK(!SD.exists("/map")); // installed map data only

    char input[]="one";
    CHECK(storage_submit_write("/Test/a",input,3,StorageMode::Replace));
    input[0]='X';
    CHECK(storage_submit_write("/Test/a","two",3,StorageMode::Append));
    CHECK(!storage_try_usb_claim());
    CHECK(storage_stats().pending==2&&storage_stats().queued_bytes==6);
    CHECK(storage_sim_pump()&&storage_sim_pump()&&!storage_sim_pump());
    CHECK(*sim_sd_files["/Test/a"]=="onetwo");
    CHECK(storage_submit_write("/Settings/a","old",3,StorageMode::Replace));
    CHECK(storage_submit_write("/Settings/a","new",3,StorageMode::Replace));
    CHECK(storage_stats().coalesced==1&&storage_stats().pending==1);
    CHECK(storage_sim_pump()&&*sim_sd_files["/Settings/a"]=="new");

    // Queue limits, reserved settings capacity, and ownership transfer.
    for(unsigned i=0;i<10;++i)CHECK(storage_submit_write("/Test/b","x",1,StorageMode::Append));
    CHECK(!storage_submit_write("/Test/b","x",1,StorageMode::Append));
    CHECK(storage_submit_write("/Settings/a","now",3,StorageMode::Replace));
    CHECK(storage_submit_write("/Settings/b","yes",3,StorageMode::Replace));
    CHECK(!storage_submit_write("/Settings/c","no",2,StorageMode::Replace));
    storage_suspend();
    CHECK(!storage_submit_write("/Test/c","x",1,StorageMode::Replace));
    CHECK(!storage_idle());
    while(storage_sim_pump()){}
    CHECK(storage_idle());
    storage_resume();
    CHECK(*sim_sd_files["/Test/b"]=="xxxxxxxxxx");

    // The POSIX/LVGL adapter protects cached image or other live files.
    lv_init();sim::initialize_filesystem();storage_bind_lvgl();
    lv_fs_file_t file{};
    CHECK(lv_fs_open(&file,"A:/Test/a",LV_FS_MODE_RD)==LV_FS_RES_OK);
    CHECK(!storage_try_usb_claim());
    CHECK(lv_fs_close(&file)==LV_FS_RES_OK);
    // A live local file lease blocks host takeover. A raw USB operation
    // blocks release until its last callback is finished.
    {
        StorageAccess lease;CHECK(bool(lease));CHECK(!storage_try_usb_claim());
    }
    CHECK(storage_try_usb_claim());
    CHECK(!storage_local_acquire()&&!storage_submit_write("/Test/a","x",1,StorageMode::Append));
    CHECK(lv_fs_open(&file,"A:/Test/a",LV_FS_MODE_RD)!=LV_FS_RES_OK);
    std::atomic<bool> visible{true};
    {
        UsbSdHostAccess in_flight(visible);
        CHECK(in_flight.admission()==UsbSdAdmission::Accepted);
        uint8_t output[1024]{};
        unsigned sectors_read=0;
        bool safe_handover=false;
        auto read=[&](uint8_t* data,uint32_t sector){
            if(sector==0){
                // Eject between the two sectors of one already accepted
                // READ10. No new host command or FAT mount may enter.
                visible.store(false);
                UsbSdHostAccess late(visible);
                storage_usb_release();
                safe_handover=late.admission()==UsbSdAdmission::Hidden &&
                    storage_usb_owned()&&!storage_idle()&&!storage_usb_acquire()&&!storage_local_acquire();
            }
            ++sectors_read;
            if(!storage_usb_owned())return false;
            memset(data,sector+1,512);
            return true;
        };
        auto write=[](uint8_t*,uint32_t){return false;};
        CHECK(usb_sd_transfer(2,0,0,output,sizeof(output),false,read,write)==UsbSdTransferResult::Ok);
        CHECK(safe_handover&&sectors_read==2&&output[0]==1&&output[512]==2);
        CHECK(storage_usb_owned()&&!storage_idle());
    } // lease drains only after the accepted transfer finishes
    CHECK(!storage_usb_owned()&&storage_idle()&&storage_needs_remount());
    CHECK(!storage_local_acquire()&&!storage_try_usb_claim());
    sim_sd_dirs.erase("/Layouts");
    storage_media_inserted(); // SDK remount completed
    CHECK(SD.exists("/Layouts")&&*sim_sd_files["/Test/a"]=="onetwo");

    // Removal cancels queued writes rather than sending them to a new card.
    CHECK(storage_submit_write("/Test/a","lost",4,StorageMode::Replace));
    storage_media_removed();
    CHECK(!storage_stats().accepting);
    CHECK(storage_sim_pump()&&storage_stats().cancelled==1);
    CHECK(*sim_sd_files["/Test/a"]=="onetwo");
    storage_media_inserted();
    CHECK(storage_request_usage()&&storage_request_usage());
    CHECK(storage_stats().pending==1&&storage_usage().pending);
    CHECK(storage_sim_pump()&&storage_usage().valid&&!storage_usage().pending);
    CHECK(storage_usage().total==SD.totalBytes());
    CHECK(storage_submit_write("/Test/fail","x",1,StorageMode::Replace));
    sim::hardware.sd_ready=false;
    CHECK(storage_sim_pump()&&storage_stats().failed==1);
    sim::hardware.sd_ready=true;
    StorageText text;text.printf("%s %d\n","sample",123);
    CHECK(text.commit("/Test/text",StorageMode::Replace)&&storage_sim_pump());
    CHECK(*sim_sd_files["/Test/text"]=="sample 123\n");
    StorageText overflow;char big[2050];memset(big,'a',sizeof(big)-1);big[sizeof(big)-1]=0;
    overflow.print(big);
    CHECK(!overflow.commit("/Test/overflow",StorageMode::Replace));
    CHECK(!SD.exists("/Test/overflow"));
    // An interrupted explicit maintenance operation survives a simulated
    // restart; even a normal reset cannot re-enable automatic SD mounting.
    CHECK(storage_recovery_start(StorageRisk::HealthCheck));
    storage_recovery_begin(false);CHECK(storage_recovery_blocked());
    CHECK(strstr(storage_recovery_reason(),"read/write")!=nullptr);
    CHECK(!storage_recovery_start(StorageRisk::Mount));
    CHECK(storage_recovery_request_retry()&&storage_recovery_take_retry()&&!storage_recovery_take_retry());
    CHECK(storage_recovery_start(StorageRisk::Mount,true));storage_recovery_finish(false);
    storage_recovery_begin(false);CHECK(storage_recovery_blocked());
    CHECK(storage_recovery_start(StorageRisk::Mount,true));storage_recovery_finish(true);
    storage_recovery_begin(false);CHECK(!storage_recovery_blocked());
    // Persist USB export from ownership through teardown and remount.
    CHECK(storage_recovery_start(StorageRisk::UsbExport));
    CHECK(storage_recovery_start_remount());
    storage_recovery_begin(false);CHECK(storage_recovery_blocked());
    CHECK(strstr(storage_recovery_reason(),"USB SD")!=nullptr);
    CHECK(storage_recovery_start(StorageRisk::Mount,true));storage_recovery_finish(true);
    CHECK(storage_recovery_start(StorageRisk::UsbExport));
    CHECK(storage_recovery_start_remount());storage_recovery_finish(false);
    storage_recovery_begin(false);CHECK(storage_recovery_blocked());
    CHECK(storage_recovery_start(StorageRisk::Mount,true));storage_recovery_finish(true);
    CHECK(storage_recovery_start(StorageRisk::UsbExport));
    CHECK(storage_recovery_start_remount());storage_recovery_finish(true);
    storage_recovery_begin(false);CHECK(!storage_recovery_blocked());
    // An ordinary I/O failure returned to the caller must not quarantine.
    CHECK(storage_recovery_start(StorageRisk::BackupRestore));storage_recovery_finish();
    storage_recovery_begin(false);CHECK(!storage_recovery_blocked());
    storage_recovery_begin(true);CHECK(storage_recovery_blocked());
    CHECK(storage_recovery_start(StorageRisk::Mount,true));storage_recovery_finish(true);
    {
        StorageExclusiveAccess backup;CHECK(bool(backup)&&!storage_idle());
        StorageAccess nested;CHECK(bool(nested));
        CHECK(!storage_try_usb_claim()&&!storage_submit_write("/Test/a","x",1,StorageMode::Append));
    }
    CHECK(storage_idle());
    CHECK(storage_submit_write("/Test/a","stale",5,StorageMode::Append));
    storage_media_removed();storage_media_inserted();
    CHECK(storage_sim_pump()&&*sim_sd_files["/Test/a"]=="onetwo");
    // Phase 5: reservation blocks all unrelated exclusive ownership.
    auto gen=storage_stats().media_generation;
    CHECK(storage_stats().state==StorageState::Ready);
    CHECK(storage_upload_reserve(gen));
    CHECK(!storage_upload_reserve(gen)&&!storage_idle());
    CHECK(!storage_try_usb_claim()&&!storage_exclusive_acquire()&&!storage_request_eject());
    CHECK(storage_begin_usb_handover());
    CHECK(storage_stats().usb_handover_pending);
    storage_upload_release(gen);
    CHECK(!storage_upload_reserve(gen));
    CHECK(storage_try_usb_claim());
    CHECK(storage_stats().state==StorageState::UsbExport&&!storage_stats().usb_handover_pending);
    storage_usb_release();
    CHECK(storage_stats().state==StorageState::UsbRemount);
    storage_media_inserted();
    CHECK(storage_stats().state==StorageState::Ready);
    // Explicit eject rejects live handles and disables admission until mount.
    {StorageAccess lease;CHECK(bool(lease));CHECK(!storage_request_eject());}
    gen=storage_stats().media_generation;
    CHECK(storage_request_eject()&&storage_eject_ready());
    CHECK(storage_stats().state==StorageState::Ejecting);
    CHECK(!storage_local_acquire()&&!storage_try_usb_claim());
    storage_eject_finish(false);
    CHECK(storage_stats().state==StorageState::Ready);
    CHECK(storage_request_eject());storage_eject_finish(true);
    CHECK(storage_stats().state==StorageState::Ejected);
    CHECK(storage_stats().media_generation!=gen&&!storage_stats().accepting);
    CHECK(!storage_upload_reserve(gen)&&!storage_try_usb_claim());
    CHECK(storage_request_mount()&&!storage_request_mount());
    CHECK(storage_take_mount_request()&&!storage_take_mount_request());
    storage_media_inserted();
    CHECK(storage_stats().state==StorageState::Ready);
    // Physical removal retains the outstanding persistent-file reservation.
    gen=storage_stats().media_generation;
    CHECK(storage_upload_reserve(gen));storage_media_removed();
    CHECK(!storage_idle()&&storage_stats().upload_reserved);
    CHECK(!storage_local_acquire()&&!storage_try_usb_claim());
    storage_upload_release(gen);CHECK(storage_idle());
    storage_media_inserted();
    // Settings priority is bounded, and writes to the same path stay ordered.
    CHECK(storage_submit_write("/Test/bulk","x",1,StorageMode::Append));
    CHECK(storage_submit_write("/Settings/p5a","a",1,StorageMode::Replace));
    CHECK(storage_submit_write("/Settings/p5b","b",1,StorageMode::Replace));
    CHECK(storage_submit_write("/Settings/p5c","c",1,StorageMode::Replace));
    while(storage_sim_pump()){}
    CHECK(*sim_sd_files["/Settings/p5a"]=="a");
    CHECK(*sim_sd_files["/Settings/p5b"]=="b");
    CHECK(*sim_sd_files["/Settings/p5c"]=="c");
    CHECK(storage_stats().priority_advances>0);
    // Phase 6: multi-block writes remain byte-exact and profiling counts work.
    const auto before=storage_stats();
    std::string payload(20001,'x');
    for(size_t i=0;i<payload.size();++i)payload[i]=char(i%251);
    CHECK(storage_submit_write("/Test/p6.bin",payload.data(),payload.size(),StorageMode::Replace));
    CHECK(storage_sim_pump());
    CHECK(*sim_sd_files["/Test/p6.bin"]==payload);
    CHECK(storage_submit_write("/Test/p6.bin","end",3,StorageMode::Append));
    CHECK(storage_sim_pump());
    CHECK(*sim_sd_files["/Test/p6.bin"]==payload+"end");
    auto s=storage_stats();
    CHECK(s.write_bytes==before.write_bytes+payload.size()+3);
    CHECK(s.write_calls==before.write_calls+2);
    CHECK(s.timing_samples==before.timing_samples+2);
    CHECK(s.peak_pending>=10&&s.peak_bytes>=payload.size());
    CHECK(s.ejects>0&&s.mounts>0&&s.removals>0);
    CHECK(s.accepted==s.completed+s.failed+s.cancelled+s.coalesced);
    // Deterministic scheduling: two overtakes, then oldest, then remaining.
    static std::string order;
    auto record=+[](const char*,const void* data,size_t n)->bool{
        if(n!=1)return false;order+=*static_cast<const char*>(data);return true;
    };
    auto submit=[&](const char* path,char id,StoragePriority priority){
        auto* p=static_cast<char*>(storage_allocate(1));if(!p)return false;*p=id;
        return storage_submit_owned_completion(path,p,1,record,storage_stats().media_generation,nullptr,priority);
    };
    CHECK(submit("/Test/low",'L',StoragePriority::Background));
    CHECK(submit("/Test/hi1",'A',StoragePriority::Interactive));
    CHECK(submit("/Test/hi2",'B',StoragePriority::Interactive));
    CHECK(submit("/Test/hi3",'C',StoragePriority::Interactive));
    while(storage_sim_pump()){}
    CHECK(order=="ABLC");
    order.clear();
    CHECK(submit("/Test/same",'1',StoragePriority::Background));
    CHECK(submit("/Test/same",'2',StoragePriority::Critical));
    while(storage_sim_pump()){}
    CHECK(order=="12");
    order.clear();
    CHECK(submit("/",'R',StoragePriority::Normal));
    CHECK(submit("/Test/tile",'T',StoragePriority::Interactive));
    while(storage_sim_pump()){}
    CHECK(order=="RT");
    static bool sensitive_called=false,sensitive_ok=false;
    auto complete=+[](bool ok){sensitive_called=true;sensitive_ok=ok;};
    auto* sensitive=static_cast<char*>(storage_allocate(1));CHECK(sensitive);*sensitive='S';
    CHECK(storage_submit_sensitive_completion("/Test/sensitive",sensitive,1,record,storage_stats().media_generation,complete));
    CHECK(storage_sim_pump()&&sensitive_called&&sensitive_ok&&order=="RTS");
    sensitive_called=false;sensitive=static_cast<char*>(storage_allocate(1));CHECK(sensitive);
    CHECK(!storage_submit_sensitive_completion("/Test/sensitive",sensitive,1,record,storage_stats().media_generation+1,complete));
    CHECK(!sensitive_called);
    auto failures=storage_stats().allocation_failures;
    CHECK(storage_allocate(0)==nullptr);
    CHECK(storage_allocate(3*1024*1024)==nullptr);
    CHECK(storage_stats().allocation_failures==failures+2);
    // P6K: case-insensitive and ancestor dependencies, even with priority.
    order.clear();
    CHECK(submit("/Test/Folder",'P',StoragePriority::Background));
    CHECK(submit("/test/folder/file",'C',StoragePriority::Critical));
    while(storage_sim_pump()){}
    CHECK(order=="PC");
    order.clear();
    CHECK(submit("/Test/Case",'a',StoragePriority::Background));
    CHECK(submit("/test/case",'b',StoragePriority::Critical));
    while(storage_sim_pump()){}
    CHECK(order=="ab");
    CHECK(storage_submit_write("/Settings/p6order","old",3,StorageMode::Replace));
    CHECK(storage_submit_write("/Settings/p6order","mid",3,StorageMode::Append));
    CHECK(storage_submit_write("/Settings/p6order","new",3,StorageMode::Replace));
    while(storage_sim_pump()){}
    CHECK(*sim_sd_files["/Settings/p6order"]=="new");
    // Accepted worker lease survives drain, while new external leases do not.
    auto lease_job=+[](const char*,const void*,size_t)->bool{StorageAccess access;return bool(access);};
    auto* token=storage_allocate(1);CHECK(token);
    CHECK(storage_submit_owned_completion("/Test/drain",token,1,lease_job,storage_stats().media_generation,nullptr));
    auto completed=storage_stats().completed;
    storage_suspend();CHECK(!storage_local_acquire());
    CHECK(storage_sim_pump()&&storage_idle());
    CHECK(storage_stats().completed==completed+1);storage_resume();
    // Reservation handover must allow its own checkpoint, but no new work.
    gen=storage_stats().media_generation;
    CHECK(storage_upload_reserve(gen)&&storage_begin_usb_handover());
    CHECK(!storage_local_acquire()&&!storage_exclusive_acquire());
    CHECK(!storage_submit_write("/Test/blocked","x",1,StorageMode::Replace));
    CHECK(!storage_upload_cleanup_acquire(gen-1));
    CHECK(storage_upload_cleanup_acquire(gen));storage_local_release();
    storage_upload_release(gen);CHECK(storage_try_usb_claim());
    storage_usb_release();storage_media_inserted();
    auto final_stats=storage_stats();
    CHECK(final_stats.accepted==final_stats.completed+final_stats.failed+final_stats.cancelled+final_stats.coalesced);
    return 0;
}
