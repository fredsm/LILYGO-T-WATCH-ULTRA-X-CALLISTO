#include "../../src/map_vector_renderer.h"
#include "../../src/map_png_decoder.h"
#include "../../src/map_tile_loader.h"
#include "../../src/map_tile_cache_policy.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
static const uint8_t png[]={
#include "../../src/sim/mock/map_tile.inc"
};
int main(){
    using namespace maps;
    CHECK(blend_png_pixel(0xf800,0,255,0,0,100)==0xf800);
    CHECK(blend_png_pixel(0xf800,0,255,0,255,0)==0xf800);
    CHECK(blend_png_pixel(0xf800,0,255,0,255,100)==0x07e0);
    CHECK(blend_png_pixel(0x0000,255,255,255,128,100)==0x8410);
    CHECK(blend_png_pixel(0x0000,255,255,255,255,50)==0x8410);
    CHECK(blend_png_pixel(0x0000,255,255,255,128,50)==0x4208);
    uint16_t* pixels=nullptr;
    CHECK(decode_png(png,sizeof(png),pixels)==TileStatus::Ready&&pixels);
    uint16_t first=pixels[0];bool different=false;
    for(size_t i=1;i<tile_pixels;++i)if(pixels[i]!=first){different=true;break;}
    CHECK(different);std::free(pixels);
    CHECK(decode_png(png,sizeof(png)-1,pixels)==TileStatus::Invalid&&!pixels);
    std::vector<uint8_t> broken(png,png+sizeof(png));broken[50]^=1;
    CHECK(decode_png(broken.data(),broken.size(),pixels)==TileStatus::Invalid&&!pixels);
    broken.assign(png,png+sizeof(png));broken[18]=2;
    CHECK(decode_png(broken.data(),broken.size(),pixels)==TileStatus::Invalid&&!pixels);
    // A stationary missing tile gets two delayed rechecks, even across tick wrap.
    GapRecovery gap{UINT32_MAX-999,0};
    CHECK(!gap.due(999)&&gap.due(1000));
    ++gap.attempts;gap.failed_at=1500;
    CHECK(!gap.due(7499)&&gap.due(7500));
    ++gap.attempts;gap.failed_at=8000;
    CHECK(!gap.due(14000)&&!gap.due(UINT32_MAX));
    // Visible tiles cannot be evicted; free slots first, then oldest unpinned.
    CacheRecord records[]={{true,1,1},{true,0,2},{true,0,4},{}};
    CHECK(eviction_candidate(records,4,5)==3);
    CHECK(pressure_candidate(records,4,5)==1);
    records[3]={true,1,0};CHECK(eviction_candidate(records,4,5)==1);
    records[1].pins=1;CHECK(eviction_candidate(records,4,5)==2);
    records[2].pins=1;CHECK(eviction_candidate(records,4,5)==-1);
    CHECK(pressure_candidate(records,4,5)==-1);
    records[1]={true,0,UINT32_MAX-3};records[2]={true,0,1};
    CHECK(eviction_candidate(records,4,3)==1);
    CHECK(pressure_candidate(records,4,3)==1);
    CacheRecord empty[3]{};CHECK(pressure_candidate(empty,3,5)==-1);
    // Moving across a tile boundary retains two existing LVGL slots.
    struct View{TileKey key;bool valid;int x,y;};
    View old[]={{ {5,1,2},true,-20,0},{{5,2,2},true,236,0},{{5,3,2},true,492,0}};
    View moved[]={{ {5,2,2},true,-20,0},{{5,3,2},true,236,0},{{5,4,2},true,492,0}};
    unsigned slots[3];retain_view_slots(old,moved,slots);
    CHECK(slots[0]==1&&slots[1]==2&&slots[2]==0);
    // Repeated world copies must keep distinct slots and nearest positions.
    View wrapped[]={{ {0,0,0},true,-200,0},{{0,0,0},true,56,0},{{0,0,0},true,312,0}};
    View shifted[]={{ {0,0,0},true,60,0},{{0,0,0},true,316,0},{{0,0,0},true,-196,0}};
    retain_view_slots(wrapped,shifted,slots);
    CHECK(slots[0]==1&&slots[1]==2&&slots[2]==0);
    // Exercise the actual storage FIFO, not a synchronous fake tile loader.
    sim::hardware.sd_ready=true;storage_init(true);storage_sim_defer(true);
    const TileKey key{2,1,1}, missing{2,0,0};
    auto file=SD.open("/map/2/1/1.png",FILE_WRITE);CHECK(bool(file));
    CHECK(file.write(png,sizeof(png))==sizeof(png));file.close();
    uint32_t gen=storage_stats().media_generation;
    TileResult result;TileKey in_flight;
    CHECK(!request_tile(key,gen-1));
    CHECK(request_tile(key,gen)&&tile_pending());
    CHECK(pending_tile_key(in_flight)&&in_flight==key);
    CHECK(!request_tile(missing,gen)&&!poll_tile(result));
    CHECK(!storage_try_usb_claim());
    CHECK(storage_sim_pump());CHECK(poll_tile(result)&&!tile_pending());
    CHECK(result.key==key&&result.generation==gen&&result.status==TileStatus::Ready&&result.pixels);
    std::free(result.pixels);
    CHECK(request_tile(missing,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Missing&&!result.pixels);
    CHECK(request_tile(key,gen));cancel_tiles();CHECK(!pending_tile_key(in_flight));
    CHECK(storage_sim_pump());CHECK(!poll_tile(result)&&!tile_pending());
    CHECK(request_tile(key,gen));storage_media_removed();
    CHECK(storage_sim_pump()&&poll_tile(result));CHECK(result.status==TileStatus::Cancelled&&!result.pixels);
    storage_media_inserted();gen=storage_stats().media_generation;
    CHECK(storage_try_usb_claim());CHECK(!request_tile(key,gen));storage_usb_release();
    CHECK(!request_tile(key,gen));storage_media_inserted();gen=storage_stats().media_generation;
    CHECK(request_tile(key,gen)&&storage_sim_pump());cancel_tiles();CHECK(!tile_pending());
    storage_sim_defer(false);
    uint16_t a565=0,b565=0xffff;maps::blend_rgb565(&a565,&b565,1,50);CHECK(a565==0x8410);
    maps::blend_rgb565(&a565,&b565,1,100);CHECK(a565==0xffff);
    return 0;
}
