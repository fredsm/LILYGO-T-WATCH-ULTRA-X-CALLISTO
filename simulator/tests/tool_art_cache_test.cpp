#include "../../src/tool_art_cache.h"
#include <array>
#include <cstdlib>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
namespace {
std::array<uint16_t,410*32> screen_pixels{};
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,screen_pixels.data(),nullptr,sizeof(screen_pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    auto* tile=lv_obj_create(lv_screen_active());lv_obj_set_size(tile,180,128);
    auto* art=lv_obj_create(tile);lv_obj_remove_style_all(art);lv_obj_set_size(art,113,113);
    lv_obj_align(art,LV_ALIGN_TOP_MID,0,0);
    auto* shape=lv_obj_create(art);lv_obj_remove_style_all(shape);lv_obj_set_size(shape,45,31);
    lv_obj_set_style_bg_color(shape,lv_color_hex(0x33cc66),0);lv_obj_set_style_bg_opa(shape,LV_OPA_COVER,0);
    lv_obj_center(shape);
    CHECK(!tool_art_cache::capture(art,64));
    sim_heap_mock::fail_psram=true;
    CHECK(!tool_art_cache::capture(art,768*1024));
    sim_heap_mock::fail_psram=false;
    CHECK(tw_memory::stats(MemoryOwner::ToolArt).bytes==0);
    auto* entry=tool_art_cache::capture(art,768*1024);
    CHECK(entry&&entry->draw.header.w==113&&entry->draw.header.h==113);
    CHECK(tw_memory::stats(MemoryOwner::ToolArt).bytes==entry->bytes);
    auto* image=tool_art_cache::image(tile,entry);
    CHECK(lv_image_get_src(image)==&entry->draw);
    lv_obj_delete(art);lv_obj_update_layout(tile);
    lv_tick_inc(40);lv_timer_handler();
    auto* check=lv_snapshot_take(image,LV_COLOR_FORMAT_ARGB8888);
    CHECK(check&&check->header.w==113&&check->header.h==113);
    const auto* center=check->data+56u*check->header.stride+56u*4;
    CHECK(center[3]==255&&center[1]>150);
    lv_draw_buf_destroy(check);lv_obj_delete(image);tool_art_cache::release(entry);
    CHECK(tw_memory::stats(MemoryOwner::ToolArt).bytes==0);
    auto* blank=lv_obj_create(tile);lv_obj_remove_style_all(blank);lv_obj_set_size(blank,32,32);
    CHECK(!tool_art_cache::capture(blank,768*1024));
    CHECK(tw_memory::stats(MemoryOwner::ToolArt).bytes==0);
    lv_deinit();std::puts("Tool artwork cache: PASS");
}
