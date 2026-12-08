#include "../../src/usb_sd_transfer.h"
#include <array>
#include <cstdio>
#include <algorithm>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    using R=UsbSdTransferResult;
    std::array<uint8_t,512> mbr{};
    CHECK(usb_sd_partition_start(mbr.data(),61071360)==0);
    mbr[510]=0x55;mbr[511]=0xaa;mbr[446+4]=0x0c;
    mbr[446+9]=8; // little-endian LBA 2048
    mbr[446+12]=0x01;mbr[446+14]=0x10;
    CHECK(usb_sd_partition_start(mbr.data(),61071360)==2048);
    CHECK(usb_sd_partition_start(mbr.data(),2048)==0);
    CHECK(usb_sd_partition_start(mbr.data(),3000)==0);
    mbr[446]=0x32;CHECK(usb_sd_partition_start(mbr.data(),61071360)==0);
    std::array<uint8_t,1536> card{};
    for(size_t i=0;i<card.size();++i)card[i]=uint8_t(i/256+i);
    unsigned reads=0,writes=0;bool fail_read=false,fail_write=false;
    auto read=[&](uint8_t* data,uint32_t lba){++reads;if(reinterpret_cast<uintptr_t>(data)%4)return false;if(fail_read||lba>=3)return false;memcpy(data,card.data()+lba*512,512);return true;};
    auto write=[&](uint8_t* data,uint32_t lba){++writes;if(reinterpret_cast<uintptr_t>(data)%4)return false;if(fail_write||lba>=3)return false;memcpy(card.data()+lba*512,data,512);return true;};
    std::array<uint8_t,1024> buf{};
    CHECK(usb_sd_transfer(3,1,0,buf.data(),1024,false,read,write)==R::Ok);
    CHECK(reads==2&&writes==0&&std::equal(buf.begin(),buf.end(),card.begin()+512));
    CHECK(usb_sd_transfer(3,0,510,buf.data(),20,false,read,write)==R::Ok);
    CHECK(std::equal(buf.begin(),buf.begin()+20,card.begin()+510));
    CHECK(usb_sd_transfer(3,0,520,buf.data(),20,false,read,write)==R::Ok);
    CHECK(std::equal(buf.begin(),buf.begin()+20,card.begin()+520));
    // Full-block host buffers can also be unaligned.
    alignas(4) std::array<uint8_t,513> unaligned{};
    CHECK(usb_sd_transfer(3,1,0,unaligned.data()+1,512,false,read,write)==R::Ok);
    CHECK(std::equal(unaligned.begin()+1,unaligned.end(),card.begin()+512));
    CHECK(usb_sd_transfer(3,1,0,unaligned.data()+1,512,true,read,write)==R::Ok);
    auto original=card;buf.fill(0xa5);
    CHECK(usb_sd_transfer(3,0,510,buf.data(),20,true,read,write)==R::Ok);
    CHECK(std::equal(card.begin(),card.begin()+510,original.begin()));
    CHECK(std::equal(card.begin()+510,card.begin()+530,buf.begin()));
    CHECK(std::equal(card.begin()+530,card.end(),original.begin()+530));
    CHECK(usb_sd_transfer(3,1,0,buf.data(),1024,true,read,write)==R::Ok);
    CHECK(std::equal(buf.begin(),buf.end(),card.begin()+512));
    unsigned nr=reads,nw=writes;
    CHECK(usb_sd_transfer(3,2,511,buf.data(),2,false,read,write)==R::Range);
    CHECK(usb_sd_transfer(3,UINT32_MAX,UINT32_MAX,buf.data(),1,true,read,write)==R::Range);
    CHECK(usb_sd_transfer(3,0,0,nullptr,1,false,read,write)==R::Range);
    CHECK(reads==nr&&writes==nw);
    fail_read=true;
    CHECK(usb_sd_transfer(3,0,0,buf.data(),512,false,read,write)==R::Read);
    CHECK(usb_sd_transfer(3,0,1,buf.data(),10,true,read,write)==R::Read&&writes==nw);
    fail_read=false;fail_write=true;
    CHECK(usb_sd_transfer(3,0,0,buf.data(),512,true,read,write)==R::Write);
    return 0;
}
