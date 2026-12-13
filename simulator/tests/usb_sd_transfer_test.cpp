#include "../../src/usb_sd_transfer.h"
#include "../../src/usb_sd_read_window.h"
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
    CHECK(usb_sd_operation_clock(8000000,false)==8000000);
    CHECK(usb_sd_operation_clock(8000000,true)==4000000);
    CHECK(usb_sd_operation_clock(4000000,true)==4000000);
    CHECK(usb_sd_operation_clock(2000000,true)==2000000);
    CHECK(usb_sd_operation_clock(1000000,true)==1000000);
    CHECK(usb_sd_slower_clock(USB_SD_START_CLOCK_HZ)==4000000);
    CHECK(usb_sd_slower_clock(4000000)==2000000);
    CHECK(usb_sd_slower_clock(2000000)==1000000);
    CHECK(usb_sd_slower_clock(1000000)==1000000);
    UsbSdReadWindow window{};
    unsigned singles=0,batches=0;
    bool fail_batch=false,fail_single=false;
    uint32_t batch_size=0;
    auto one=[&](uint8_t* p,uint32_t lba){
        ++singles;if(fail_single)return false;memset(p,uint8_t(lba),512);return true;
    };
    auto many=[&](uint8_t* p,uint32_t lba,uint32_t count){
        ++batches;batch_size=count;
        if(reinterpret_cast<uintptr_t>(p)%4||count<2||count>4||lba+count>512)return false;
        for(uint32_t i=0;i<count;++i)memset(p+i*512,uint8_t(lba+i),512);
        return !fail_batch;
    };
    using S=UsbSdReadSource;
    CHECK(window.read(buf.data(),0,44,one,many)==S::Single);
    CHECK(window.read(buf.data(),1,44,one,many)==S::Batch&&batch_size==4);
    CHECK(window.read(buf.data(),2,44,one,many)==S::Cache&&buf[0]==2);
    CHECK(window.read(buf.data(),4,44,one,many)==S::Cache&&buf[511]==4);
    CHECK(window.read(buf.data(),5,44,one,many)==S::Batch&&buf[0]==5);
    CHECK(singles==1&&batches==2);
    window.invalidate(); // after a write, the old prefetched bytes are unavailable
    CHECK(window.read(buf.data(),6,44,one,many)==S::Single&&singles==2);
    fail_batch=true;
    CHECK(window.read(buf.data(),7,44,one,many)==S::Single&&buf[0]==7);
    CHECK(window.cooldown!=0&&batches==3);
    CHECK(window.read(buf.data(),8,44,one,many)==S::Single&&batches==3);
    const unsigned cooldown_before=window.cooldown,failures_before=window.failures;
    window.invalidate();
    CHECK(window.cooldown==cooldown_before&&window.failures==failures_before);
    CHECK(window.read(buf.data(),9,44,one,many)==S::Single&&batches==3);
    fail_single=true;
    CHECK(window.read(buf.data(),10,44,one,many)==S::Failed);
    CHECK(window.read(buf.data(),44,44,one,many)==S::Failed);
    window=UsbSdReadWindow{};fail_single=false;fail_batch=false;
    CHECK(window.read(buf.data(),9,44,one,many)==S::Single);
    CHECK(window.read(buf.data(),10,44,one,many)==S::Batch&&batch_size==2);
    CHECK(window.read(buf.data(),11,44,one,many)==S::Cache&&buf[0]==11);
    CHECK(window.read(buf.data(),12,44,one,many)==S::Single);
    CHECK(window.read(buf.data(),13,44,one,many)==S::Single);
    window=UsbSdReadWindow{};fail_batch=true;
    CHECK(window.read(buf.data(),0,512,one,many)==S::Single);
    CHECK(window.read(buf.data(),1,512,one,many)==S::Single&&window.cooldown==127);
    fail_batch=false;
    for(uint32_t lba=2;lba<=128;++lba)CHECK(window.read(buf.data(),lba,512,one,many)==S::Single);
    CHECK(window.cooldown==0);
    CHECK(window.read(buf.data(),129,512,one,many)==S::Batch);
    CHECK(window.batch_sectors==4&&window.cached_sectors==0);
    CHECK(window.read(buf.data(),130,512,one,many)==S::Cache);
    CHECK(window.cached_sectors==1);window.invalidate();CHECK(window.unused_sectors==2);
    window=UsbSdReadWindow{};
    CHECK(window.read(buf.data(),0,512,one,many)==S::Single);
    CHECK(window.read(buf.data(),1,512,one,many)==S::Batch&&batch_size==4);
    CHECK(window.read(buf.data(),20,512,one,many)==S::Single);
    CHECK(window.read(buf.data(),21,512,one,many)==S::Batch&&batch_size==4);
    CHECK(window.read(buf.data(),40,512,one,many)==S::Single);
    CHECK(window.read(buf.data(),41,512,one,many)==S::Batch&&batch_size==2);
    CHECK(window.read(buf.data(),42,512,one,many)==S::Cache);
    CHECK(window.read(buf.data(),43,512,one,many)==S::Batch&&batch_size==4);
    UsbSdClockRecovery recovery;
    for(unsigned i=0;i<255;++i)CHECK(recovery.success(2000000,0,512)==2000000);
    CHECK(recovery.success(2000000,0,512)==4000000);
    recovery.failure();
    for(unsigned i=0;i<1023;++i)CHECK(recovery.success(4000000,0,512)==4000000);
    CHECK(recovery.success(4000000,0,512)==8000000);
    CHECK(recovery.success(2000000,0,512)==2000000);
    return 0;
}
