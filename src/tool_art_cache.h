#pragma once
#include "memory_manager.h"
#include <lvgl.h>
#include <new>

// Cache only immutable decorative artwork. The caller owns all image
// widgets referencing an Entry and must keep it alive until those are gone.
namespace tool_art_cache {
struct Entry {
    lv_draw_buf_t draw{};
    size_t bytes=0;
};
inline void release(Entry* entry){
    if(!entry)return;
    const auto bytes=entry->bytes;
    entry->~Entry();
    tw_memory::release(MemoryOwner::ToolArt,entry,bytes);
}
inline Entry* capture(lv_obj_t* art,size_t budget){
    constexpr auto format=LV_COLOR_FORMAT_ARGB8888;
    lv_obj_update_layout(art);
    const int w=lv_obj_get_width(art),h=lv_obj_get_height(art);
    if(w<=0||h<=0||w>128||h>128)return nullptr;
    const auto stride=lv_draw_buf_width_to_stride(w,format);
    const size_t pixels=size_t(stride)*h;
    const size_t bytes=sizeof(Entry)+pixels+LV_DRAW_BUF_ALIGN;
    if(!stride||bytes>budget)return nullptr;
    auto* mem=tw_memory::allocate(MemoryOwner::ToolArt,bytes);
    if(!mem)return nullptr;
    auto* entry=new(mem)Entry{};
    entry->bytes=bytes;
    auto* data=static_cast<uint8_t*>(lv_draw_buf_align(reinterpret_cast<uint8_t*>(entry+1),format));
    if(lv_draw_buf_init(&entry->draw,w,h,format,stride,data,pixels)!=LV_RESULT_OK||
       lv_snapshot_take_to_draw_buf(art,format,&entry->draw)!=LV_RESULT_OK||
       entry->draw.header.w!=unsigned(w)||entry->draw.header.h!=unsigned(h)||
       entry->draw.header.stride!=stride){
        release(entry);return nullptr;
    }
    // Do not replace original artwork with a blank or unexpectedly opaque
    // capture (e.g. a hidden tile or an unsupported renderer).
    bool visible=false,transparent=false;
    for(int y=0;y<h&&!(visible&&transparent);++y)
        for(int x=0;x<w&&!(visible&&transparent);++x){
            const uint8_t a=data[size_t(y)*stride+size_t(x)*4+3];
            visible|=a!=0;transparent|=a==0;
        }
    if(!visible||!transparent){release(entry);return nullptr;}
    return entry;
}
inline lv_obj_t* image(lv_obj_t* parent,Entry* entry){
    auto* img=lv_image_create(parent);
    lv_image_set_src(img,&entry->draw);
    lv_obj_align(img,LV_ALIGN_TOP_MID,0,0);
    lv_obj_clear_flag(img,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_add_flag(img,LV_OBJ_FLAG_GESTURE_BUBBLE);
    return img;
}
}
