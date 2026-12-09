#pragma once
#include "usb_sd_transfer.h"

enum class UsbSdReadSource { Failed, Single, Cache, Batch };
// Session-local read ahead. Only consecutive host requests trigger CMD18;
// random reads, one-sector tails and all writes use the existing path.
// The word-aligned buffer is accessed by the pinned SPI driver's CPU,
// not via a DMA descriptor.
struct UsbSdReadWindow {
    static constexpr uint32_t max_blocks=4;
    alignas(4) uint8_t bytes[max_blocks*USB_SD_SECTOR_SIZE];
    uint32_t start=0,count=0,last=UINT32_MAX;
    unsigned cooldown=0,failures=0;
    static constexpr unsigned cooldown_reads=128;

    void invalidate(){count=0;last=UINT32_MAX;} // retain fallback state

    template<class ReadOne,class ReadMany>
    UsbSdReadSource read(uint8_t* out,uint32_t lba,uint32_t sectors,
                         ReadOne read_one,ReadMany read_many){
        if(lba>=sectors)return UsbSdReadSource::Failed;
        if(count&&lba>=start&&lba-start<count){
            memcpy(out,bytes+(lba-start)*USB_SD_SECTOR_SIZE,USB_SD_SECTOR_SIZE);
            last=lba;
            return UsbSdReadSource::Cache;
        }
        // Never expose partial or stale data if a block read fails.
        count=0;
        if(!cooldown&&failures<3&&last!=UINT32_MAX&&lba==last+1&&
           !usb_sd_near_tail(lba,sectors)&&sectors-lba-USB_SD_TAIL_GUARD>=2){
            const uint32_t available=sectors-lba-USB_SD_TAIL_GUARD;
            const uint32_t n=available<max_blocks?available:max_blocks;
            if(read_many(bytes,lba,n)){
                start=lba;count=n;last=lba;
                memcpy(out,bytes,USB_SD_SECTOR_SIZE);
                return UsbSdReadSource::Batch;
            }
            ++failures;cooldown=cooldown_reads;
        }
        if(!read_one(out,lba)){last=UINT32_MAX;return UsbSdReadSource::Failed;}
        if(cooldown)--cooldown;
        last=lba;
        return UsbSdReadSource::Single;
    }
};
