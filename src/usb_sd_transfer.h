#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <limits.h>

// TinyUSB offsets are byte offsets within the starting logical block.
// The SPI SD driver exposes exactly one 512-byte sector at a time.
enum class UsbSdTransferResult { Ok, Range, Read, Write };
constexpr uint32_t USB_SD_SECTOR_SIZE=512;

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
