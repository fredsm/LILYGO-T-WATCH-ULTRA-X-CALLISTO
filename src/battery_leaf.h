#pragma once
#include <lvgl.h>
#include "power_manager.h"

// The clock and PIN keypad share the same compact, non-interactive battery row.
namespace battery_leaf {
constexpr int gap=4, size=20, slot=size+gap, battery_width=70;
inline int inset(){return power_save_enabled()?slot:0;}

// Two antialiased 20 x 20 alpha masks, kept in flash. No font or filesystem dependency.
inline const lv_image_dsc_t* icon(bool saving){
    alignas(4) static const uint8_t outline[] = {
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 14,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 43,184,128,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 78,184,255,255,128,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 35,135,227,255,255,255,255,106,  0,
          0,  0,  0,  0,  0,  0,  0,  0, 21,120,205,255,255,255,198, 85,149,255, 85,  0,
          0,  0,  0,  0,  0,  0, 43,170,248,255,255,220,128, 35,  0,  0,170,255, 57,  0,
          0,  0,  0,  0,  7,156,255,255,241,149, 50,  0,  0,  0,  0,  0,213,255, 28,  0,
          0,  0,  0, 14,213,255,234,106,  7,  0,  0,  0, 99,234, 64,  7,255,234,  0,  0,
          0,  0,  0,163,255,191, 21,  0,  0,  0, 21,170,255,205, 21, 64,255,184,  0,  0,
          0,  0, 35,255,241, 21,  0,  0,  0, 78,234,255,128,  7,  0,149,255,106,  0,  0,
          0,  0, 99,255,142,  0,  0,  0,142,255,220, 57,  0,  0,  7,241,255, 21,  0,  0,
          0,  0,128,255, 92,  0,  7,184,255,163,  7,  0,  0,  0,113,255,170,  0,  0,  0,
          0,  0,128,255, 85, 21,198,255,120,  0,  0,  0,  0, 43,248,248, 43,  0,  0,  0,
          0,  0,120,255,156,213,248, 99,  0,  0,  0,  0, 50,234,255,128,  0,  0,  0,  0,
          0,  0, 78,255,255,255,106,  0,  0, 14, 64,156,248,255,149,  0,  0,  0,  0,  0,
          0,  0, 64,255,255,255,255,255,255,255,255,255,241,113,  0,  0,  0,  0,  0,  0,
          0, 43,234,255,163,156,198,213,213,213,177,106, 14,  0,  0,  0,  0,  0,  0,  0,
         43,234,255,149,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
        170,255,149,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
         64,106,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    };
    alignas(4) static const uint8_t solid[] = {
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 14,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 43,184,128,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 78,184,255,255,128,  0,
          0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 35,135,227,255,255,255,255,106,  0,
          0,  0,  0,  0,  0,  0,  0,  0, 21,120,205,255,255,255,255,255,255,255, 85,  0,
          0,  0,  0,  0,  0,  0, 43,170,248,255,255,255,255,255,255,255,255,255, 57,  0,
          0,  0,  0,  0,  7,156,255,255,255,255,255,255,255,255,255,255,255,255, 28,  0,
          0,  0,  0, 14,213,255,255,255,255,255,255,255,156, 21,191,255,255,234,  0,  0,
          0,  0,  0,163,255,255,255,255,255,255,234, 85,  0, 50,234,255,255,184,  0,  0,
          0,  0, 35,255,255,255,255,255,255,177, 21,  0,128,248,255,255,255,106,  0,  0,
          0,  0, 99,255,255,255,255,255,113,  0, 35,198,255,255,255,255,255, 21,  0,  0,
          0,  0,128,255,255,255,248, 71,  0, 92,248,255,255,255,255,255,170,  0,  0,  0,
          0,  0,128,255,255,234, 57,  0,135,255,255,255,255,255,255,248, 43,  0,  0,  0,
          0,  0,120,255,255, 85,  7,156,255,255,255,255,255,255,255,128,  0,  0,  0,  0,
          0,  0, 78,255,255,241,184,255,255,255,255,255,255,255,149,  0,  0,  0,  0,  0,
          0,  0, 64,255,255,255,255,255,255,255,255,255,241,113,  0,  0,  0,  0,  0,  0,
          0, 43,234,255,163,156,198,213,213,213,177,106, 14,  0,  0,  0,  0,  0,  0,  0,
         43,234,255,149,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
        170,255,149,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
         64,106,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    };
    static const lv_image_dsc_t icons[]={
        {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.flags=0,.w=size,.h=size,.stride=size},
         .data_size=sizeof(outline),.data=outline},
        {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.flags=0,.w=size,.h=size,.stride=size},
         .data_size=sizeof(solid),.data=solid}
    };
    return &icons[saving?1:0];
}

inline void draw(lv_event_t* e){
    // Read the live mode at paint time, including the first locked glance frame.
    if(!power_save_enabled())return;
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_target(e)),&area);
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    const bool saving=power_mode()==PowerMode::Saving;
    *static_cast<bool*>(lv_event_get_user_data(e))=saving;
    d.src=icon(saving);
    d.recolor=lv_color_hex(0x45DB82);
    d.recolor_opa=LV_OPA_COVER;
    lv_draw_image(lv_event_get_layer(e),&d,&area);
}

struct Indicator {
    lv_obj_t *leaf=nullptr,*body=nullptr,*nub=nullptr;
    int offset=-1;
    bool filled=false;
    void build(lv_obj_t* container,lv_obj_t* cell,lv_obj_t* terminal){
        body=cell;nub=terminal;
        leaf=lv_obj_create(container);
        lv_obj_remove_style_all(leaf);
        lv_obj_set_size(leaf,size,size);
        lv_obj_clear_flag(leaf,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        lv_obj_add_event_cb(leaf,draw,LV_EVENT_DRAW_MAIN,&filled);
        refresh();
    }
    void refresh(){
        if(!leaf)return;
        const int x=inset();
        if(offset!=x){
            offset=x;
            lv_obj_set_width(lv_obj_get_parent(leaf),battery_width+x);
            lv_obj_set_x(body,x);
            lv_obj_set_x(nub,x+60);
            if(x)lv_obj_clear_flag(leaf,LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(leaf,LV_OBJ_FLAG_HIDDEN);
        }
        const bool active=power_mode()==PowerMode::Saving;
        if(x && filled!=active)lv_obj_invalidate(leaf);
    }
};
}
