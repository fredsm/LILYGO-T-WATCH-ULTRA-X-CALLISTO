#include "tool_policy.h"
#include "usb_sd.h"
#include "usb_sd_transfer.h"
#include "usb_sd_host_access.h"
#include "usb_sd_read_window.h"
#include <new>
#include "task_policy.h"
#include "memory_manager.h"
#include <cstdlib>
#include <Arduino.h>
#include <SD.h>
#include "storage_manager.h"
#include "i2c_bus_manager.h"
#include "radio_control.h"
#include <SPI.h>
#include <atomic>
#include <freertos/semphr.h>
#include <LilyGoLib.h>
#include "USB.h"
#include "USBMSC.h"
#include "esp32-hal-tinyusb.h"

#if !CONFIG_TINYUSB_MSC_ENABLED
#error "TinyUSB MSC is not enabled in this build"
#endif

// Exactly one SD LUN. The LilyGoLib build patch disables its unused MSC.
// Register before the Arduino USB CDC stack starts.
static USBMSC s_msc;
static bool s_inited=false;
static std::atomic<bool> s_running{false},s_stop_requested{false},s_host_seen{false},s_release_pending{false};
static std::atomic<uint32_t> s_release_at{0};
static std::atomic<uint32_t> s_last_io_ms{0},s_sectors{0};
static std::atomic<uint32_t> s_reads{0},s_writes{0},s_errors{0},s_retries{0},s_late_io{0};
static std::atomic<bool> s_ejected{false};
static std::atomic<uint32_t> s_failed_sector{UINT32_MAX},s_clock_limit{USB_SD_START_CLOCK_HZ};
static std::atomic<uint32_t> s_batch_clock{USB_SD_START_CLOCK_HZ},s_batch_lba{UINT32_MAX};
static std::atomic<uint8_t> s_batch_fault{0},s_single_fault{0};
static std::atomic<bool> s_batch_phase{false},s_batch_paused{false};
static UsbSdClockRecovery s_single_recovery; // worker only
static uint32_t s_handover_started=0; // UI owner
static std::atomic<uint32_t> s_mount_start{0},s_ready_ms{UINT32_MAX},s_first_read_ms{UINT32_MAX};
static std::atomic<uint32_t> s_read_kib_s{0},s_write_kib_s{0},s_cache_hits{0},s_batch_reads{0},s_batch_fallbacks{0};
// Only the serialized MSC task updates these totals; the UI resets them
// before publishing a new medium, after the preceding leases have drained.
struct TransferMeter {
    uint64_t bytes=0,us=0;
    uint32_t sample(uint32_t size,uint32_t elapsed){
        bytes+=size;us+=elapsed?elapsed:1;
        return uint32_t((bytes*1000000)/us/1024);
    }
};
static TransferMeter s_read_meter,s_write_meter;
static std::atomic<uint32_t> s_batch_sectors{0},s_cached_sectors{0},s_unused_sectors{0};
static std::atomic<bool> s_empty_probed{false},s_media_changed{false},s_preparing{false};
static std::atomic<bool> s_reconnecting{false};
// UI task only: a new export after a previous one gets a fresh USB session.
static bool s_exported_once=false;
static uint32_t s_disconnect_at=0;
static constexpr uint32_t reconnect_delay_ms=1500;
// The background preflight owns this short-lived PSRAM cache until it
// publishes success. Thereafter only the serialized MSC callback accesses it; release waits
// for the raw I/O leases to drain before freeing it.
struct BootCache {
    uint8_t bytes[2][USB_SD_SECTOR_SIZE];
    uint32_t partition;
    bool valid;
    UsbSdReadWindow window;
};
static BootCache* s_cache=nullptr;
static std::atomic<uint32_t> s_boot_lba{UINT32_MAX};
enum class Probe { Idle, Running, Passed, Failed, Cancelled };
static std::atomic<Probe> s_probe{Probe::Idle};
// Keep the preflight worker for the export session. TinyUSB owns the
// request buffer until the worker returns; it never performs SPI itself.
// One request at a time (TinyUSB serializes MSC commands).
static StaticSemaphore_t s_request_mem,s_done_mem;
static SemaphoreHandle_t s_request=nullptr,s_done=nullptr;
static std::atomic<bool> s_worker_alive{false},s_worker_stop{false};
static std::atomic<bool> s_latched{false};
static std::atomic<uint8_t> s_raw_fault{0},s_write_token{0xff};
static std::atomic<uint32_t> s_write_clock{0};
// Only the serialized raw worker switches this policy, across complete
// write/sync operations including every nested SPI transaction.
static std::atomic<bool> s_write_phase{false};
static unsigned s_consecutive_failures=0; // worker only
static bool s_radio_paused=false; // UI only; retained until FAT remount
enum class RawOp : uint8_t { Read, ReadMany, Write, Sync };
struct RawRequest {
    uint8_t* data;
    uint32_t sector,count;
    RawOp op;
    bool ok;
};
static RawRequest s_raw{};
uint32_t usb_sd_spi_limit_hz(){return s_batch_phase.load()?s_batch_clock.load():usb_sd_operation_clock(s_clock_limit.load(),s_write_phase.load());}

enum class Fault { None, Init, Geometry, Setup, Busy, Range, Read, Write, ProbeRead, ProbeMismatch, ProbeMemory, Connect, RadioBusy, RawInit, Power, Sync };
static std::atomic<Fault> s_fault{Fault::None};

struct UsbAccess {
    bool held=storage_usb_acquire();
    ~UsbAccess(){if(held)storage_usb_io_release();}
};

static int32_t fail_io(Fault fault,uint8_t sense,uint8_t asc)
{
    s_fault.store(fault);++s_errors;
    tud_msc_set_sense(0,sense,asc,0);
    return -1;
}
static bool read_physical(uint8_t* data,uint32_t sector,bool probe=false){
    // The caller holds an SD lease for the whole command. A host command
    // admitted before eject must finish, even when the medium is now hidden.
    if(!storage_stats().media||(probe&&s_stop_requested.load()))return false;
    // During preflight try 8, 4, 2 and 1 MHz. During a host command allow
    // only one retry; subsequent commands inherit the reduced clock.
    unsigned retries=probe?3:1;
    do{
        if(SD.readRAW(data,sector)){
            if(!probe)s_clock_limit.store(s_single_recovery.success(s_clock_limit.load(),sector,s_sectors.load()));
            return true;
        }
        s_single_recovery.failure();
        s_single_fault.store(SD.rawError());
        s_raw_fault.store(SD.rawError());
        s_failed_sector.store(sector);
        auto clock=s_clock_limit.load();
        if(clock>USB_SD_MIN_CLOCK_HZ)s_clock_limit.store(usb_sd_slower_clock(clock));
        if(!retries--||!storage_stats().media||(probe&&s_stop_requested.load()))return false;
        ++s_retries;
    }while(true);
}
static bool raw_request(uint8_t* data,uint32_t sector,RawOp op,uint32_t count=1){
    if(!s_worker_alive.load()||!storage_usb_owned())return false;
    s_raw={data,sector,count,op,false};
    xSemaphoreGive(s_request);
    // The worker owns the request until completion. A timed-out caller
    // must not return its stack buffer while SPI could still write to it.
    xSemaphoreTake(s_done,portMAX_DELAY);
    return s_raw.ok;
}
static bool read_cached(uint8_t* data,uint32_t sector){
    if(!storage_stats().media)return false;
    if(s_cache&&s_cache->valid){
        if(sector==0){memcpy(data,s_cache->bytes[0],USB_SD_SECTOR_SIZE);++s_cache_hits;return true;}
        if(s_cache->partition&&sector==s_cache->partition){
            memcpy(data,s_cache->bytes[1],USB_SD_SECTOR_SIZE);++s_cache_hits;return true;
        }
    }
    auto one=[](uint8_t* out,uint32_t lba){return raw_request(out,lba,RawOp::Read);};
    auto many=[](uint8_t* out,uint32_t lba,uint32_t n){
        if(raw_request(out,lba,RawOp::ReadMany,n)){++s_batch_reads;return true;}
        ++s_batch_fallbacks;
        return false;
    };
    if(!s_cache)return one(data,sector);
    const auto source=s_cache->window.read(data,sector,s_sectors.load(),one,many);
    s_batch_sectors.store(s_cache->window.batch_sectors);s_cached_sectors.store(s_cache->window.cached_sectors);s_unused_sectors.store(s_cache->window.unused_sectors);
    s_batch_paused.store(s_cache->window.cooldown!=0||s_cache->window.failures>=3);
    if(source==UsbSdReadSource::Cache)++s_cache_hits;
    return source!=UsbSdReadSource::Failed;
}
static bool prepare_raw(){
    if(s_stop_requested.load()||!storage_stats().media)return false;
    // SD.end closes FAT/VFS and raw driver; no local lease is admitted now.
    SD.end();
    if(!i2c_bus_ready(0x34)){s_fault.store(Fault::Power);return false;}
    auto before=i2c_bus_failures();
    instance.powerControl(POWER_SD_CARD,false);
    delay(100);
    if(i2c_bus_failures()!=before){s_fault.store(Fault::Power);return false;}
    if(s_stop_requested.load()||!storage_stats().media)return false;
    instance.powerControl(POWER_SD_CARD,true);
    delay(100);
    if(i2c_bus_failures()!=before){s_fault.store(Fault::Power);return false;}
    if(!SD.beginRAW(SD_CS,SPI,s_clock_limit.load())){
        s_raw_fault.store(SD.rawError());s_fault.store(Fault::RawInit);return false;
    }
    if(SD.numSectors()!=s_sectors.load()||SD.sectorSize()!=USB_SD_SECTOR_SIZE){
        s_fault.store(Fault::Geometry);return false;
    }
    return true;
}
static void preflight(void*){
    constexpr uint32_t stack=8192;
    tw_memory::stack_enter(MemoryOwner::Storage,stack);
    Probe result=Probe::Failed;
    {
        UsbAccess access;
        if(access.held&&s_cache&&!s_stop_requested.load()&&prepare_raw()){
            alignas(4) uint8_t scratch[USB_SD_SECTOR_SIZE];
            auto verify=[&](uint32_t lba,unsigned slot){
                s_boot_lba.store(lba);
                for(;;){
                    if(!read_physical(scratch,lba,true)){s_fault.store(Fault::ProbeRead);return false;}
                    memcpy(s_cache->bytes[slot],scratch,sizeof(scratch));
                    if(!read_physical(scratch,lba,true)){s_fault.store(Fault::ProbeRead);return false;}
                    if(!memcmp(s_cache->bytes[slot],scratch,sizeof(scratch)))return true;
                    s_failed_sector.store(lba);
                    auto clock=s_clock_limit.load();
                    if(clock<=USB_SD_MIN_CLOCK_HZ||s_stop_requested.load()){
                        s_fault.store(Fault::ProbeMismatch);return false;
                    }
                    s_clock_limit.store(usb_sd_slower_clock(clock));++s_retries;
                }
            };
            if(verify(0,0)&&!s_stop_requested.load()){
                s_cache->partition=usb_sd_partition_start(s_cache->bytes[0],s_sectors.load());
                if(!s_cache->partition||verify(s_cache->partition,1)){
                    // Read beyond the boot cache, including the FAT32 FSInfo
                    // sector. Do not advertise media that fails ordinary reads.
                    bool readable=true;
                    const uint32_t base=s_cache->partition;
                    for(uint32_t i=1;i<=8&&i<s_sectors.load()-base;++i){
                        s_boot_lba.store(base+i);
                        if(!read_physical(scratch,base+i,true)){
                            s_fault.store(Fault::ProbeRead);readable=false;break;
                        }
                    }
                    if(readable){s_cache->valid=true;result=Probe::Passed;}
                }
            }
        }else if(s_fault.load()==Fault::None)s_fault.store(Fault::ProbeRead);
        if(s_stop_requested.load())result=Probe::Cancelled;
        if(result==Probe::Failed)++s_errors;
    } // all I/O leases released before handing completion to the UI
    s_probe.store(result);
    if(result==Probe::Passed){
        for(;;){
            xSemaphoreTake(s_request,portMAX_DELAY);
            if(s_worker_stop.load())break;
            s_raw.ok=false;
            if(storage_usb_owned()&&storage_stats().media&&!s_latched.load()){
                if(s_raw.op==RawOp::ReadMany){
                    // Speculative CMD18 is optional. The framework marks an
                    // unsuccessful multi-read uninitialized; the demand read
                    // below can recover with the original single-sector path.
                    s_batch_phase.store(true);
                    s_raw.ok=SD.readRAWBlocks(s_raw.data,s_raw.sector,s_raw.count);
                    s_batch_phase.store(false);
                    if(!s_raw.ok){
                        s_batch_fault.store(SD.rawError());s_batch_lba.store(s_raw.sector);
                        s_batch_clock.store(usb_sd_slower_clock(s_batch_clock.load()));
                        // Do not penalize single reads before their own recovery attempt.
                    }
                }else if(s_raw.op==RawOp::Read)s_raw.ok=read_physical(s_raw.data,s_raw.sector);
                else if(s_raw.op==RawOp::Write){
                    // A successful WRITE10 must mean the card accepted and
                    // completed programming; no retry of ambiguous writes.
                    s_write_phase.store(true);
                    s_write_clock.store(usb_sd_spi_limit_hz());
                    s_raw.ok=SD.writeRAW(s_raw.data,s_raw.sector);
                    s_write_token.store(SD.rawWriteToken());
                    if(s_raw.ok)s_raw.ok=SD.syncRAW();
                    s_write_phase.store(false);
                    if(!s_raw.ok)s_failed_sector.store(s_raw.sector);
                }else {
                    s_write_phase.store(true);
                    s_raw.ok=SD.syncRAW();
                    s_write_phase.store(false);
                }
                if(s_raw.ok)s_consecutive_failures=0;
                else if(s_raw.op!=RawOp::ReadMany){
                    if(s_raw.op!=RawOp::Read)s_raw_fault.store(SD.rawError());
                    if(++s_consecutive_failures>=3||s_raw.op!=RawOp::Read)s_latched.store(true);
                }
            }
            xSemaphoreGive(s_done);
        }
    }
    tw_memory::stack_leave(MemoryOwner::Storage,stack);
    s_worker_alive.store(false);
    vTaskDelete(nullptr);
}
static int32_t transfer(uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t size,bool writing)
{
    UsbSdHostAccess access(s_running);
    if(access.admission()==UsbSdAdmission::Hidden){
        // Late host reads/writes are normal for an empty removable LUN.
        // Reject them without touching SD or counting a transport failure.
        if(s_ejected.load())++s_late_io;
        tud_msc_set_sense(0,SCSI_SENSE_NOT_READY,0x3a,0);return -1;
    }
    if(access.admission()==UsbSdAdmission::Unavailable)
        return fail_io(Fault::Busy,SCSI_SENSE_NOT_READY,0x3a);
    if(s_latched.load()){
        tud_msc_set_sense(0,SCSI_SENSE_NOT_READY,0x04,0);return -1;
    }
    s_host_seen.store(true);
    const uint32_t io_start=micros();
    // Any host write invalidates the startup cache, even on failure.
    auto write=[](uint8_t* data,uint32_t sector){
        if(s_cache){s_cache->valid=false;s_cache->window.invalidate();s_unused_sectors.store(s_cache->window.unused_sectors);}
        if(!storage_stats().media)return false;
        return raw_request(data,sector,RawOp::Write);
    };
    const auto result=usb_sd_transfer(s_sectors.load(),lba,offset,buffer,size,writing,
        read_cached,write);
    switch(result){
        case UsbSdTransferResult::Range:return fail_io(Fault::Range,SCSI_SENSE_ILLEGAL_REQUEST,0x21);
        case UsbSdTransferResult::Read:return fail_io(Fault::Read,SCSI_SENSE_MEDIUM_ERROR,0x11);
        case UsbSdTransferResult::Write:return fail_io(Fault::Write,SCSI_SENSE_MEDIUM_ERROR,0x0c);
        default:break;
    }
    const uint32_t elapsed=uint32_t(micros()-io_start);
    if(writing){++s_writes;s_write_kib_s.store(s_write_meter.sample(size,elapsed));}
    else{
        ++s_reads;s_read_kib_s.store(s_read_meter.sample(size,elapsed));
        uint32_t unset=UINT32_MAX;
        s_first_read_ms.compare_exchange_strong(unset,uint32_t(millis()-s_mount_start.load()));
    }
    s_media_changed.store(false);
    s_last_io_ms.store(millis());
    return int32_t(size);
}
static int32_t on_read(uint32_t lba,uint32_t offset,void* buffer,uint32_t size)
{
    return transfer(lba,offset,static_cast<uint8_t*>(buffer),size,false);
}
static int32_t on_write(uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t size)
{
    return transfer(lba,offset,buffer,size,true);
}

// The Arduino 2.x MSC callback returns zero when mediaPresent is false.
// TinyUSB treats zero as "retry", not an error. Override that path for our
// single LUN: late host reads/writes are rejected without touching SD.
extern "C" int32_t __wrap_tud_msc_read10_cb(uint8_t lun,uint32_t lba,uint32_t offset,void* buffer,uint32_t size){
    return lun==0?on_read(lba,offset,buffer,size):-1;
}
extern "C" int32_t __wrap_tud_msc_write10_cb(uint8_t lun,uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t size){
    return lun==0?on_write(lba,offset,buffer,size):-1;
}

// Arduino 2.x does not signal a medium change after an empty LUN was
// probed. Report one UNIT ATTENTION so hosts can refresh the geometry.
extern "C" bool __wrap_tud_msc_test_unit_ready_cb(uint8_t lun){
    if(lun!=0||!s_running.load()){
        if(lun==0)s_empty_probed.store(true);
        tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3a,0);return false;
    }
    if(s_latched.load()){tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x04,0);return false;}
    s_host_seen.store(true);
    if(s_media_changed.exchange(false)){
        tud_msc_set_sense(lun,0x06,0x28,0);
        return false;
    }
    return true;
}
extern "C" void __wrap_tud_msc_capacity_cb(uint8_t lun,uint32_t* blocks,uint16_t* size){
    const bool ready=lun==0&&s_running.load();
    *blocks=ready?s_sectors.load():0;
    *size=ready?USB_SD_SECTOR_SIZE:0;
    if(ready){s_host_seen.store(true);s_media_changed.store(false);}
    else {if(lun==0)s_empty_probed.store(true);tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3a,0);}
}
extern "C" int32_t __real_tud_msc_scsi_cb(uint8_t lun,const uint8_t cmd[16],void* buffer,uint16_t size);
extern "C" int32_t __wrap_tud_msc_scsi_cb(uint8_t lun,const uint8_t cmd[16],void* buffer,uint16_t size){
    if(lun!=0||!s_running.load()){
        tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3a,0);return -1;
    }
    // The raw SD driver completes writes synchronously, and TinyUSB
    // serializes WRITE10 and SYNCHRONIZE CACHE in its command task.
    if(cmd[0]==0x35||cmd[0]==0x91){
        UsbSdHostAccess access(s_running);
        if(access.admission()==UsbSdAdmission::Hidden){
            tud_msc_set_sense(0,SCSI_SENSE_NOT_READY,0x3a,0);return -1;
        }
        if(access.admission()!=UsbSdAdmission::Accepted||s_latched.load()||!raw_request(nullptr,0,RawOp::Sync))
            return fail_io(Fault::Sync,SCSI_SENSE_MEDIUM_ERROR,0x0c);
        return 0;
    }
    return __real_tud_msc_scsi_cb(lun,cmd,buffer,size);
}

static void hide_medium(){
    if(!s_running.exchange(false))return;
    s_ejected.store(true);
    s_msc.mediaPresent(false);
    s_media_changed.store(false);
    s_release_at.store(millis());
    s_release_pending.store(true);
}

static bool on_start_stop(uint8_t power_condition,bool start,bool load_eject)
{
    (void)power_condition;
    // Host eject is authoritative. Hide the medium now; the UI task releases
    // ownership after the current BOT command has had time to finish.
    if(load_eject&&!start)hide_medium();
    else if(start&&load_eject&&!s_running.load()){
        tud_msc_set_sense(0,SCSI_SENSE_NOT_READY,0x3a,0);return false;
    }
    return true;
}

void usb_sd_init()
{
    if(s_inited)return;
    s_msc.vendorID("LilyGo");
    s_msc.productID("T-Watch SD");
    s_msc.productRevision("1.4");
    s_msc.onRead(on_read);
    s_msc.onWrite(on_write);
    s_msc.onStartStop(on_start_stop);
    s_msc.mediaPresent(false);
    // Leave the drive empty until explicit mount, even when boot has no card.
    if(!s_msc.begin(1,USB_SD_SECTOR_SIZE)||!USB.begin()){
        s_fault.store(Fault::Init);return;
    }
    s_inited=true;
}

static bool start_export_now()
{
    if(!tool_policy_enabled("SD Manager"))return false;
    if(!s_inited){s_fault.store(Fault::Init);return false;}
    if(s_running.load()||s_preparing.load()||s_reconnecting.load())return !s_stop_requested.load();
    if(s_release_pending.load()||storage_usb_owned()||storage_needs_remount()||s_worker_alive.load())return false;
    free(s_cache);s_cache=nullptr;s_boot_lba.store(UINT32_MAX);s_probe.store(Probe::Idle);
    s_latched.store(false);s_consecutive_failures=0;s_raw_fault.store(0);s_write_token=0xff;s_write_clock=0;
    s_reads=0;s_writes=0;s_errors=0;s_retries=0;s_late_io=0;s_ejected=false;s_failed_sector=UINT32_MAX;s_clock_limit=USB_SD_START_CLOCK_HZ;s_write_phase=false;s_fault.store(Fault::None);
    s_mount_start=millis();s_ready_ms=UINT32_MAX;s_first_read_ms=UINT32_MAX;
    s_read_kib_s=0;s_write_kib_s=0;s_cache_hits=0;s_batch_reads=0;s_batch_fallbacks=0;
    s_read_meter=TransferMeter{};s_write_meter=TransferMeter{};
    s_batch_sectors=0;s_cached_sectors=0;s_unused_sectors=0;
    s_batch_clock=USB_SD_START_CLOCK_HZ;s_batch_lba=UINT32_MAX;s_batch_fault=0;s_single_fault=0;
    s_batch_phase=false;s_batch_paused=false;s_single_recovery=UsbSdClockRecovery{};
    storage_release_image_cache();
    if(!storage_idle()||!storage_stats().accepting){s_fault.store(Fault::Busy);return false;}
    if(!radio_control_usb_pause()){s_fault.store(Fault::RadioBusy);return false;}
    s_radio_paused=true;
    // Keep this NVS marker armed from export admission until after the
    // guarded FAT remount. No NVS writes are made in the TinyUSB task.
    if(!storage_recovery_start(StorageRisk::UsbExport)){
        s_fault.store(Fault::Busy);radio_control_usb_resume();s_radio_paused=false;return false;
    }
    if(!storage_try_usb_claim()){
        s_fault.store(Fault::Busy);storage_recovery_finish(true);
        radio_control_usb_resume();s_radio_paused=false;return false;
    }
    const uint64_t sectors=SD.numSectors();
    const auto secsize=SD.sectorSize();
    if(!sectors||sectors>UINT32_MAX||secsize!=USB_SD_SECTOR_SIZE){
        s_fault.store(Fault::Geometry);storage_usb_release();return false;
    }
    if(!s_msc.begin(uint32_t(sectors),USB_SD_SECTOR_SIZE)){
        s_fault.store(Fault::Setup);storage_usb_release();return false;
    }
    // Verify the MBR and partition boot sector before announcing the drive.
    // Do not block the UI or USB task on a slow/failed card read.
    s_sectors.store(uint32_t(sectors));s_last_io_ms.store(0);
    s_stop_requested.store(false);s_host_seen.store(false);
    s_cache=static_cast<BootCache*>(storage_allocate(sizeof(BootCache)));
    if(!s_cache||!tw_memory::optional_stack_ready(8192,false)){
        free(s_cache);s_cache=nullptr;s_fault.store(Fault::ProbeMemory);storage_usb_release();return false;
    }
    new(s_cache) BootCache{};
    if(!s_request)s_request=xSemaphoreCreateBinaryStatic(&s_request_mem);
    if(!s_done)s_done=xSemaphoreCreateBinaryStatic(&s_done_mem);
    if(!s_request||!s_done){
        free(s_cache);s_cache=nullptr;s_fault.store(Fault::ProbeMemory);storage_usb_release();return false;
    }
    // Drain stale notification from the previous session, if any.
    xSemaphoreTake(s_request,0);xSemaphoreTake(s_done,0);
    s_worker_stop.store(false);s_worker_alive.store(true);
    s_probe.store(Probe::Running);s_preparing.store(true);
    if(watch_tasks::start_background(preflight,"usb_sd_io",8192,nullptr)!=pdPASS){
        s_worker_alive.store(false);
        s_preparing.store(false);s_probe.store(Probe::Idle);
        free(s_cache);s_cache=nullptr;s_fault.store(Fault::ProbeMemory);storage_usb_release();return false;
    }
    return true;
}

bool usb_sd_start(){
    if(!tool_policy_enabled("SD Manager")||!s_inited)return false;
    if(storage_usb_handover_pending())return true;
    if(storage_stats().upload_reserved){
        if(!storage_begin_usb_handover())return false;
        s_handover_started=millis();s_fault.store(Fault::None);return true;
    }
    return start_export_now();
}
void usb_sd_stop()
{
    if(storage_usb_handover_pending()){storage_cancel_usb_handover();return;}
    if(usb_sd_preparing()){s_stop_requested.store(true);return;}
    if(!s_running.load())return;
    s_stop_requested.store(true);
    if(!storage_stats().media)hide_medium(); // physically removed SD
    // A never-connected export can be stopped immediately.
    else if(!s_host_seen.load()&&!tud_connected()&&!tud_mounted())hide_medium();
}

// Only an explicit watch-side confirmation after safe host eject may
// substitute for START STOP UNIT. Never infer eject from an idle/read counter.
void usb_sd_confirm_ejected(){
    if(usb_sd_preparing()){usb_sd_stop();return;}
    if(!s_running.load())return;
    s_stop_requested.store(true);
    hide_medium();
}
bool usb_sd_media_present(){return s_running.load();}
bool usb_sd_reconnecting(){return s_reconnecting.load();}
bool usb_sd_preparing(){return storage_usb_handover_pending()||s_preparing.load()||s_reconnecting.load();}
static void publish_medium(bool notify_change){
    const bool probed=s_empty_probed.exchange(false);
    s_media_changed.store(notify_change&&probed&&tud_mounted());
    s_ready_ms.store(uint32_t(millis()-s_mount_start.load()));
    s_running.store(true);s_msc.mediaPresent(true);
    s_exported_once=true;
}
static bool physically_unplugged(){
    if(!i2c_bus_ready(0x34))return false;
    const auto before=i2c_bus_failures();
    const bool cable=instance.pmu.isVbusIn();
    return i2c_bus_failures()==before&&!cable;
}
bool usb_sd_stop_pending(){return s_stop_requested.load()||s_release_pending.load();}
void usb_sd_service()
{
    if(storage_usb_handover_pending()){
        if(!tool_policy_enabled("SD Manager")||!storage_stats().media||uint32_t(millis()-s_handover_started)>=15000){storage_cancel_usb_handover();s_fault.store(Fault::Busy);}
        else if(storage_idle()){
            if(!start_export_now()){storage_cancel_usb_handover();s_fault.store(Fault::Busy);}
        }
    }
    if(s_preparing.load()){
        auto result=s_probe.load();
        if(result!=Probe::Running){
            s_preparing.store(false);
            if(result==Probe::Passed&&!s_stop_requested.load()&&storage_stats().media){
                // Some hosts keep the empty LUN cached after eject. On repeat
                // exports only, disconnect once after verification, then publish
                // the medium BEFORE reconnecting. Never reset the watch or
                // disconnect repeatedly while waiting for host I/O.
                if(s_exported_once&&(tud_connected()||tud_mounted())&&!physically_unplugged()){
                    if(tud_disconnect()){
                        s_disconnect_at=millis();s_reconnecting.store(true);
                    }else{
                        s_fault.store(Fault::Connect);
                        publish_medium(true);
                    }
                }else publish_medium(true);
            }else{
                storage_usb_release();s_stop_requested.store(false);
            }
        }
    }
    if(s_reconnecting.load()&&uint32_t(millis()-s_disconnect_at)>=reconnect_delay_ms){
        // Restore CDC even if MOUNT was cancelled during the disconnect.
        const bool publish=!s_stop_requested.load()&&storage_stats().media;
        if(publish)publish_medium(false);
        if(!tud_connect()){
            s_fault.store(Fault::Connect);
            if(publish)hide_medium();
        }
        s_reconnecting.store(false);
        if(!publish){storage_usb_release();s_stop_requested.store(false);}
    }
    if(s_running.load()){
        if(tud_connected()||tud_mounted())s_host_seen.store(true);
        if(s_stop_requested.load()){
            if(!storage_stats().media)hide_medium();
            // ESP32-S3 can retain its configured flag when unplugged.
            else if(physically_unplugged())hide_medium();
        }
    }
    if(s_release_pending.load()&&uint32_t(millis()-s_release_at.load())>=350){
        if(s_release_pending.exchange(false)){
            storage_usb_release();
            s_stop_requested.store(false);
        }
    }
    if(!storage_usb_owned()&&!usb_sd_preparing()){
        // All callbacks hold a USB lease while awaiting their worker request.
        // No pending transfer can remain once the ownership gate is released.
        if(s_worker_alive.load()&&!s_worker_stop.exchange(true))xSemaphoreGive(s_request);
        if(s_cache&&!s_worker_alive.load()){free(s_cache);s_cache=nullptr;}
        if(s_radio_paused&&!s_worker_alive.load()&&
           (!storage_needs_remount()||!storage_stats().media||storage_recovery_blocked())){
            radio_control_usb_resume();s_radio_paused=false;
        }
    }
}

bool usb_sd_is_running(){return storage_usb_owned();}
bool usb_sd_host_active()
{
    uint32_t last=s_last_io_ms.load();
    return s_running.load()&&last!=0&&(millis()-last)<2000;
}
uint64_t usb_sd_card_bytes()
{
    if(storage_usb_owned())return uint64_t(s_sectors.load())*USB_SD_SECTOR_SIZE;
    StorageAccess lease;return lease?uint64_t(SD.numSectors())*SD.sectorSize():0;
}
UsbSdDiagnostics usb_sd_diagnostics()
{
    const char* hint=nullptr;
    switch(s_fault.load()){
        case Fault::Init:hint="USB initialization failed";break;
        case Fault::Geometry:hint="Invalid SD sector geometry";break;
        case Fault::Setup:hint="USB capacity setup failed";break;
        case Fault::Busy:hint="SD busy - retry";break;
        case Fault::Range:hint="USB sector out of range";break;
        case Fault::Read:hint="USB sector read failed";break;
        case Fault::Write:hint="USB sector write failed";break;
        case Fault::ProbeRead:hint="Boot sector read failed";break;
        case Fault::ProbeMismatch:hint="Boot sector reads differ";break;
        case Fault::ProbeMemory:hint="Not enough memory - retry";break;
        case Fault::Connect:hint="USB reconnect failed";break;
        case Fault::RadioBusy:hint="Stop active LoRa/NFC first";break;
        case Fault::RawInit:hint="Raw SD initialization failed";break;
        case Fault::Power:hint="SD power control failed";break;
        case Fault::Sync:hint="SD write sync failed";break;
        default:break;
    }
    const auto fault=s_fault.load();
    if(fault==Fault::Read||fault==Fault::Write||fault==Fault::ProbeRead||
       fault==Fault::RawInit||fault==Fault::Sync){
        switch(s_raw_fault.load()){
            case 1:hint="SD busy timeout";break;
            case 2:hint="SD command timeout";break;
            case 3:hint="SD command CRC error";break;
            case 4:hint="SD command rejected";break;
            case 5:hint="SD data token timeout";break;
            case 6:hint="SD data CRC error";break;
            case 7:hint="SD write rejected";break;
            case 8:hint="SD write CRC rejected";break;
            case 9:hint="SD write response timeout";break;
            case 10:hint="SD programming timeout";break;
            case 11:hint="SD write status error";break;
        }
    }
    return {s_reads.load(),s_writes.load(),s_errors.load(),hint,s_retries.load(),s_failed_sector.load(),s_clock_limit.load(),s_boot_lba.load(),s_latched.load(),s_late_io.load(),s_ready_ms.load(),s_first_read_ms.load(),s_read_kib_s.load(),s_write_kib_s.load(),s_cache_hits.load(),s_batch_reads.load(),s_batch_fallbacks.load(),s_write_token.load(),s_write_clock.load(),s_batch_clock.load(),s_batch_lba.load(),s_batch_fault.load(),s_single_fault.load(),s_batch_paused.load(),s_batch_sectors.load(),s_cached_sectors.load(),s_unused_sectors.load()};
}
