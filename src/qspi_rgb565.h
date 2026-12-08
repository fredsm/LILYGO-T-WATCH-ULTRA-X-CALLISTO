#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Copy RGB565 from PSRAM into the internal DMA band, swapping bytes within
// each pixel, not pixel order. memcpy avoids unaligned/aliasing accesses.
inline void qspi_copy_rgb565(uint8_t* dst,const uint8_t* src,size_t len,bool swap){
    if(!swap){memcpy(dst,src,len);return;}
    size_t i=0;
    for(;len-i>=4;i+=4){
        uint32_t word;
        memcpy(&word,src+i,4);
        word=((word&0x00ff00ffu)<<8)|((word&0xff00ff00u)>>8);
        memcpy(dst+i,&word,4);
    }
    if(len-i>=2){dst[i]=src[i+1];dst[i+1]=src[i];i+=2;}
    if(i<len)dst[i]=src[i]; // defensive; valid RGB565 payloads are even
}
