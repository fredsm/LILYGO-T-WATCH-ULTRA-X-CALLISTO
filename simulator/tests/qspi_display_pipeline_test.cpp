#include "../../src/qspi_display_pipeline.h"
#include "../../src/qspi_rgb565.h"
#include <cstdlib>
#include <algorithm>
#include <vector>
#define CHECK(x) do{if(!(x))std::abort();}while(0)
struct Fake {
    uint64_t now=0;
    bool pending=false, pending_poll=false, stuck=false, reject=false, error=false, stall_command=false, stall_pixel=false;
    unsigned queues=0, waits=0;
    struct Tx{bool pixels;uint8_t command;std::vector<uint8_t> bytes;};
    std::vector<Tx> history;
    static bool queue(void* c,bool pixels,uint8_t cmd,const uint8_t* data,size_t n,bool swap){
        auto& f=*static_cast<Fake*>(c);CHECK(!f.pending);
        ++f.queues;
        if(f.reject)return false;
        f.pending=true;
        Tx t{pixels,cmd,{}};
        if(n)t.bytes.assign(data,data+n);
        if(swap)for(size_t i=0;i<n;i+=2)std::swap(t.bytes[i],t.bytes[i+1]);
        f.history.push_back(t);
        if((f.stall_command && !pixels)||(f.stall_pixel&&pixels))f.stuck=true;
        return true;
    }
    static QspiReap reap(void* c,uint32_t ms){
        auto& f=*static_cast<Fake*>(c);CHECK(f.pending);
        if(ms)++f.waits;
        if(f.error)return QspiReap::Error;
        if(f.pending_poll&&!ms)return QspiReap::Pending;
        if(f.stuck){f.now+=uint64_t(ms)*1000;return QspiReap::Pending;}
        f.now+=100;f.pending=false;return QspiReap::Complete;
    }
    static uint64_t time(void* c){return static_cast<Fake*>(c)->now;}
};
int main(){
    Fake f;QspiPipeline p({&f,Fake::queue,Fake::reap,Fake::time});
    p.enable();
    uint8_t pixels[]={0x12,0x34,0x56,0x78};
    CHECK(p.flush(22,4,2,1,pixels));
    CHECK(f.history.size()==4 && f.pending);
    CHECK(f.history[0].command==0x2a && f.history[0].bytes==std::vector<uint8_t>({0,22,0,23}));
    CHECK(f.history[1].command==0x2b && f.history[1].bytes==std::vector<uint8_t>({0,4,0,4}));
    CHECK(f.history[2].command==0x2c && f.history[2].bytes.empty());
    CHECK(f.history[3].pixels && f.history[3].bytes==std::vector<uint8_t>({0x34,0x12,0x78,0x56}));
    pixels[0]=0; // LVGL may reuse its source independently of the DMA copy
    CHECK(f.history[3].bytes[1]==0x12);
    CHECK(p.wait() && p.stats().completed==1 && p.stats().bytes==4);
    // A not-yet-reaped final band must not discard the following dirty rectangle.
    CHECK(p.flush(22,4,2,1,pixels));f.pending_poll=true;
    CHECK(p.flush(22,6,2,1,pixels)&&p.stats().dropped==0);f.pending_poll=false;
    CHECK(p.wait());
    // A stuck pixel transfer does not release the DMA descriptor or allow commands.
    CHECK(p.flush(22,4,2,1,pixels)); f.stuck=true;
    CHECK(!p.wait());auto s=p.stats();CHECK(s.pending && s.quarantined && s.timeouts==1);
    auto waits=f.waits, queues=f.queues;
    CHECK(!p.wait() && !p.command(0x10,nullptr,0) && !p.flush(22,4,2,1,pixels));
    CHECK(f.waits==waits && f.queues==queues && p.stats().timeouts==1);
    // Late completion reaps the old buffer; cooldown ends before repaint.
    f.stuck=false;CHECK(!p.service());CHECK(p.stats().recoveries==1);
    f.now+=100001;CHECK(p.service());CHECK(!p.service());
    p.pause(true);CHECK(!p.flush(22,4,2,1,pixels));CHECK(p.stats().dropped_paused==1);CHECK(p.command(0x10,nullptr,0));
    p.pause(false);CHECK(p.command(0x11,nullptr,0));
    // Queue rejection is distinct from timeout; no phantom in-flight descriptor.
    f.reject=true;CHECK(!p.flush(22,4,2,1,pixels));CHECK(!p.stats().pending);
    CHECK(p.stats().errors==1&&p.stats().dropped_failed==1);f.reject=false;f.now+=100001;CHECK(p.service());
    // Abandoning a window command must never send pixels to a stale window.
    f.stall_command=true;queues=f.queues;CHECK(!p.flush(22,4,2,1,pixels));
    CHECK(f.queues==queues+1 && p.stats().quarantined);
    f.stall_command=false;f.stuck=false;p.pause(true);CHECK(!p.service());
    f.now+=100001;CHECK(!p.service());p.pause(false);CHECK(p.service());
    // Last flush may time out with no LVGL wait callback; service still detects it.
    CHECK(p.flush(22,4,2,1,pixels));f.stuck=true;f.now+=21000;
    CHECK(!p.service() && p.stats().quarantined);
    f.stuck=false;CHECK(!p.service());f.now+=100001;CHECK(p.service());
    CHECK(!p.flush(0,0,500,500,pixels));CHECK(!p.stats().pending);
    // A larger PSRAM render strip is tiled into bounded, contiguous DMA bands.
    Fake g;QspiPipeline big({&g,Fake::queue,Fake::reap,Fake::time});big.enable();
    constexpr uint16_t w=410,h=38;
    std::vector<uint8_t> region(size_t(w)*h*2);
    for(size_t i=0;i<region.size();++i)region[i]=uint8_t(i%251);
    CHECK(big.flush_region(0,20,w,h,region.data()));
    CHECK(g.pending&&big.stats().flushes==5&&big.stats().completed==4);
    size_t at=0;unsigned y=20;
    for(size_t i=0;i<g.history.size();i+=4){
        CHECK(g.history[i].command==0x2a&&g.history[i].bytes==std::vector<uint8_t>({0,0,1,153}));
        const auto& pixels=g.history[i+3].bytes;
        auto rows=pixels.size()/(2*w);
        CHECK(pixels.size()<=QspiPipeline::capacity&&rows>0&&!(rows&1)&&!(y&1));
        const auto end=y+rows-1;
        CHECK(g.history[i+1].command==0x2b&&g.history[i+1].bytes==std::vector<uint8_t>({uint8_t(y>>8),uint8_t(y),uint8_t(end>>8),uint8_t(end)}));
        for(size_t j=0;j<pixels.size();++j)CHECK(pixels[j]==region[at+(j^1)]);
        at+=pixels.size();y+=rows;
    }
    CHECK(at==region.size()&&y==20+h&&big.wait()&&big.stats().completed==5);
    CHECK(g.history[3].bytes.size()==size_t(w)*8*2); // 9 rows fit, but violate panel alignment
    // Failure on an intermediate band must not send subsequent commands.
    g.stall_pixel=true;auto prior=g.queues;
    CHECK(!big.flush_region(0,20,w,h,region.data())&&g.queues==prior+4);
    CHECK(big.stats().quarantined&&big.stats().pending);
    CHECK(!big.flush_region(0,20,w,h,region.data())&&g.queues==prior+4);
    g.stall_pixel=false;g.stuck=false;CHECK(!big.service());g.now+=100001;CHECK(big.service());
    CHECK(!big.flush_region(0,0,410,502,region.data())&&!big.stats().pending);

    // The 64 KiB configuration must exercise more than one former 32 KiB
    // region while keeping every individual DMA transaction <= 8 KiB.
    CHECK(QspiPipeline::render_capacity==65536&&QspiPipeline::capacity==8192);
    // All bands must satisfy the Ultra's row rounder, including odd-width
    // dirty rectangles (x1=1) and rotated 502-pixel-wide areas.
    for(uint16_t width: {uint16_t(2),uint16_t(127),uint16_t(400),uint16_t(409),uint16_t(410),uint16_t(502)}){
        Fake geom;QspiPipeline aligned({&geom,Fake::queue,Fake::reap,Fake::time});aligned.enable();
        const uint16_t height=(QspiPipeline::render_capacity/(size_t(width)*2))&~1u;
        std::vector<uint8_t> source(size_t(width)*height*2,0xab);
        CHECK(aligned.flush_region(width&1,22,width,height,source.data(),false));
        CHECK(aligned.wait());
        size_t sent=0;unsigned next=22;
        for(size_t j=0;j<geom.history.size();j+=4){
            const auto& window=geom.history[j+1].bytes;
            const unsigned first=(unsigned(window[0])<<8)|window[1];
            const unsigned last=(unsigned(window[2])<<8)|window[3];
            CHECK(first==next&&!(first&1)&&(last&1)&&last>=first);
            CHECK(geom.history[j+3].bytes.size()==size_t(last-first+1)*width*2);
            sent+=geom.history[j+3].bytes.size();next=last+1;
        }
        CHECK(sent==source.size()&&next==22u+height);
    }
    Fake bad;QspiPipeline invalid({&bad,Fake::queue,Fake::reap,Fake::time});invalid.enable();
    CHECK(!invalid.flush_region(0,21,410,38,region.data())&&bad.queues==0);
    CHECK(!invalid.flush_region(0,20,410,37,region.data())&&bad.queues==0);
    CHECK(invalid.stats().dropped_invalid==2);
    // Word copy is byte-exact for aligned and unaligned PSRAM source/destinations.
    std::vector<uint8_t> input(8200),dest(8200,0xee);
    for(size_t i=0;i<input.size();++i)input[i]=uint8_t(i*37);
    for(size_t offset=0;offset<4;++offset)for(size_t len:{size_t(2),size_t(6),size_t(8192)}){
        qspi_copy_rgb565(dest.data()+offset,input.data()+offset,len,true);
        for(size_t i=0;i<len;++i)CHECK(dest[offset+i]==input[offset+(i^1)]);
        qspi_copy_rgb565(dest.data()+offset,input.data()+offset,len,false);
        for(size_t i=0;i<len;++i)CHECK(dest[offset+i]==input[offset+i]);
    }

}
