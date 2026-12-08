#include "tool_policy.h"
#include "usb_sd.h"
#include "usb_sd_transfer.h"
#include <Arduino.h>
#include <SD.h>
#include "storage_manager.h"
#include <atomic>
#include <LilyGoLib.h>
#include "USB.h"
#include "USBMSC.h"
#include "esp32-hal-tinyusb.h"

#if !CONFIG_TINYUSB_MSC_ENABLED
#error "TinyUSB MSC is not enabled in this build"
#endif

// Exactly one SD LUN. Register before the Arduino USB CDC stack starts.
static USBMSC s_msc;
static bool s_inited=false;
static std::atomic<bool> s_running{false};
static std::atomic<uint32_t> s_last_io_ms{0},s_sectors{0};
static std::atomic<uint32_t> s_reads{0},s_writes{0},s_errors{0};
enum class Fault { None, Init, Geometry, Setup, Connect, Busy, Range, Read, Write };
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
static int32_t transfer(uint32_t lba,uint32_t offset,uint8_t* buffer,uint32_t size,bool writing)
{
    UsbAccess access;
    if(!access.held||!s_running.load())
        return fail_io(Fault::Busy,SCSI_SENSE_NOT_READY,0x3a);
    const auto result=usb_sd_transfer(s_sectors.load(),lba,offset,buffer,size,writing,
        [](uint8_t* data,uint32_t sector){return SD.readRAW(data,sector);},
        [](uint8_t* data,uint32_t sector){return SD.writeRAW(data,sector);});
    switch(result){
        case UsbSdTransferResult::Range:return fail_io(Fault::Range,SCSI_SENSE_ILLEGAL_REQUEST,0x21);
        case UsbSdTransferResult::Read:return fail_io(Fault::Read,SCSI_SENSE_MEDIUM_ERROR,0x11);
        case UsbSdTransferResult::Write:return fail_io(Fault::Write,SCSI_SENSE_MEDIUM_ERROR,0x0c);
        default:break;
    }
    if(writing)++s_writes;else ++s_reads;
    Fault reconnect=Fault::Connect;s_fault.compare_exchange_strong(reconnect,Fault::None);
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

static bool on_start_stop(uint8_t power_condition,bool start,bool load_eject)
{
    (void)power_condition;
    // Ignore eject commands for an empty LUN or a previous USB session.
    if(load_eject&&!start&&s_running.exchange(false)){
        s_msc.mediaPresent(false);
        storage_usb_release();
    }
    return true;
}

void usb_sd_init()
{
    if(s_inited)return;
    s_msc.vendorID("LilyGo");
    s_msc.productID("T-Watch SD");
    s_msc.productRevision("1.1");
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

bool usb_sd_start()
{
    if(!tool_policy_enabled("SD Manager"))return false;
    if(!s_inited){s_fault.store(Fault::Init);return false;}
    if(s_running.load())return true;
    s_reads=0;s_writes=0;s_errors=0;s_fault.store(Fault::None);
    storage_release_image_cache();
    if(!storage_try_usb_claim()){s_fault.store(Fault::Busy);return false;}
    const uint64_t sectors=SD.numSectors();
    const auto secsize=SD.sectorSize();
    if(!instance.isCardReady()||!sectors||sectors>UINT32_MAX||secsize!=USB_SD_SECTOR_SIZE){
        s_fault.store(Fault::Geometry);storage_usb_release();return false;
    }
    if(!s_msc.begin(uint32_t(sectors),USB_SD_SECTOR_SIZE)){
        s_fault.store(Fault::Setup);storage_usb_release();return false;
    }
    // A host may cache the empty LUN that it probed during boot. Briefly
    // disconnect the composite device before revealing populated media, then
    // let it enumerate again. This also reconnects the serial (CDC) port.
    const bool connected=tud_connected()||tud_mounted();
    const bool reenumerate=connected&&tud_disconnect();
    if(reenumerate)delay(250);
    else if(connected)s_fault.store(Fault::Connect); // physical reconnect remains possible
    s_sectors.store(uint32_t(sectors));s_last_io_ms.store(0);
    tud_msc_set_sense(0,SCSI_SENSE_NONE,0,0);
    s_running.store(true);
    s_msc.mediaPresent(true);
    if(reenumerate&&!tud_connect()){
        s_msc.mediaPresent(false);s_running.store(false);
        s_fault.store(Fault::Connect);storage_usb_release();return false;
    }
    return true;
}

void usb_sd_stop()
{
    if(!s_running.exchange(false))return;
    s_msc.mediaPresent(false);
    storage_usb_release();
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
    return storage_stats().media?uint64_t(SD.numSectors())*SD.sectorSize():0;
}
UsbSdDiagnostics usb_sd_diagnostics()
{
    const char* hint=nullptr;
    switch(s_fault.load()){
        case Fault::Init:hint="USB initialization failed";break;
        case Fault::Geometry:hint="Invalid SD sector geometry";break;
        case Fault::Setup:hint="USB capacity setup failed";break;
        case Fault::Connect:hint="Reconnect USB cable";break;
        case Fault::Busy:hint="SD busy - retry";break;
        case Fault::Range:hint="USB sector out of range";break;
        case Fault::Read:hint="USB sector read failed";break;
        case Fault::Write:hint="USB sector write failed";break;
        default:break;
    }
    return {s_reads.load(),s_writes.load(),s_errors.load(),hint};
}
