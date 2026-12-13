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
    // Keep the proven four-block transaction size. Track useful cache hits
    // separately from speculative reads for later hardware tuning.
    uint32_t cached_sectors=0,batch_sectors=0,unused_sectors=0;
    uint8_t consumed=0;
    unsigned waste_streak=0;
    unsigned cooldown=0,failures=0;
    static constexpr unsigned cooldown_reads=128;

    void discard(){unsigned unused=0;for(uint32_t i=0;i<count;++i)if(!(consumed&(1u<<i)))++unused;unused_sectors+=unused;if(count){if(unused>=2){if(waste_streak<3)++waste_streak;}else if(waste_streak)--waste_streak;}count=0;consumed=0;}
    void invalidate(){discard();last=UINT32_MAX;} // retain fallback state

    template<class ReadOne,class ReadMany>
    UsbSdReadSource read(uint8_t* out,uint32_t lba,uint32_t sectors,
                         ReadOne read_one,ReadMany read_many){
        if(lba>=sectors)return UsbSdReadSource::Failed;
        if(count&&lba>=start&&lba-start<count){
            memcpy(out,bytes+(lba-start)*USB_SD_SECTOR_SIZE,USB_SD_SECTOR_SIZE);
            consumed|=uint8_t(1u<<(lba-start));++cached_sectors;
            last=lba;
            return UsbSdReadSource::Cache;
        }
        // Never expose partial or stale data if a block read fails.
        discard();
        if(!cooldown&&failures<3&&last!=UINT32_MAX&&lba==last+1&&
           !usb_sd_near_tail(lba,sectors)&&sectors-lba-USB_SD_TAIL_GUARD>=2){
            const uint32_t available=sectors-lba-USB_SD_TAIL_GUARD;
            const uint32_t target=waste_streak>=2?2:max_blocks;
            const uint32_t n=available<target?available:target;
            if(read_many(bytes,lba,n)){
                start=lba;count=n;last=lba;consumed=1;batch_sectors+=n;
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
