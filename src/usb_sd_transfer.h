#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <limits.h>

// TinyUSB offsets are byte offsets within the starting logical block.
// The SPI SD driver uses 512-byte logical sectors.
enum class UsbSdTransferResult { Ok, Range, Read, Write };
constexpr uint32_t USB_SD_SECTOR_SIZE=512;
constexpr uint32_t USB_SD_START_CLOCK_HZ=8000000;
constexpr uint32_t USB_SD_MIN_CLOCK_HZ=1000000;
constexpr uint32_t USB_SD_WRITE_MAX_CLOCK_HZ=4000000;
constexpr uint32_t usb_sd_operation_clock(uint32_t read_limit,bool writing){
    return writing&&read_limit>USB_SD_WRITE_MAX_CLOCK_HZ?USB_SD_WRITE_MAX_CLOCK_HZ:read_limit;
}
constexpr uint32_t usb_sd_slower_clock(uint32_t hz){
    return hz>USB_SD_MIN_CLOCK_HZ?hz/2:USB_SD_MIN_CLOCK_HZ;
}

// Keep speculative reads away from the final 32 logical sectors.
constexpr uint32_t USB_SD_TAIL_GUARD=32;
inline bool usb_sd_near_tail(uint32_t lba,uint32_t sectors){
    return lba>=sectors||sectors-lba<=USB_SD_TAIL_GUARD;
}
// Bounded single-read promotion: at most two probes per export. A failed
// promotion follows the ordinary retry path; no changes to write handling.
struct UsbSdClockRecovery {
    unsigned streak=0,promotions=0;
    void failure(){streak=0;}
    uint32_t success(uint32_t hz,uint32_t lba,uint32_t sectors){
        if(hz>=USB_SD_START_CLOCK_HZ||promotions>=2||usb_sd_near_tail(lba,sectors))return hz;
        if(++streak<(promotions?1024u:256u))return hz;
        streak=0;++promotions;
        return hz*2;
    }
};

// Read the first usable primary partition's start from a conventional MBR.
// Superfloppy/blank/unknown layouts may have no partition table; sector 0
// is still tested. Do not assume an arbitrary sector such as 2048.
inline uint32_t usb_sd_partition_start(const uint8_t* mbr,uint32_t sectors){
    if(mbr[510]!=0x55||mbr[511]!=0xaa)return 0;
    auto le32=[](const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);};
    for(unsigned i=0;i<4;++i){
        const uint8_t* e=mbr+446+16*i;
        if((e[0]!=0&&e[0]!=0x80)||!e[4])continue;
        uint32_t start=le32(e+8),count=le32(e+12);
        if(start&&start<sectors&&count&&count<=sectors-start)return start;
    }
    return 0;
}
template<class Read, class Write>
UsbSdTransferResult usb_sd_transfer(uint32_t sectors,uint32_t lba,uint32_t offset,
    uint8_t* data,uint32_t size,bool writing,Read read,Write write)
{
    const uint64_t start=uint64_t(lba)*USB_SD_SECTOR_SIZE+offset;
    const uint64_t capacity=uint64_t(sectors)*USB_SD_SECTOR_SIZE;
    if(!sectors||start>capacity||size>capacity-start||size>INT32_MAX||(!data&&size))
        return UsbSdTransferResult::Range;
    uint32_t sector=uint32_t(start/USB_SD_SECTOR_SIZE);
    uint32_t pos=uint32_t(start%USB_SD_SECTOR_SIZE);
    // Use word-aligned staging even for full sectors: USB packet buffers
    // need not meet SPI buffer alignment requirements. No heap allocation.
    alignas(4) uint8_t scratch[USB_SD_SECTOR_SIZE];
    while(size){
        const uint32_t remaining=USB_SD_SECTOR_SIZE-pos;
        const uint32_t chunk=size<remaining?size:remaining;
        if(!pos&&chunk==USB_SD_SECTOR_SIZE){
            if(writing){
                memcpy(scratch,data,chunk);
                if(!write(scratch,sector))return UsbSdTransferResult::Write;
            }else{
                if(!read(scratch,sector))return UsbSdTransferResult::Read;
                memcpy(data,scratch,chunk);
            }
        }else{
            if(!read(scratch,sector))return UsbSdTransferResult::Read;
            if(writing){
                memcpy(scratch+pos,data,chunk);
                if(!write(scratch,sector))return UsbSdTransferResult::Write;
            }else memcpy(data,scratch+pos,chunk);
        }
        data+=chunk;size-=chunk;++sector;pos=0;
    }
    return UsbSdTransferResult::Ok;
}
