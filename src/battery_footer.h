#pragma once
#include <lvgl.h>
#include "battery_leaf.h"
#include "status_cache.h"

// Screen-owned battery footer, matching the watch face. Cache-only refresh;
// no direct PMU access or additional hardware polling.
struct BatteryFooter {
    lv_obj_t *fill=nullptr,*label=nullptr,*nub=nullptr;
    battery_leaf::Indicator leaf;
    int previous_pct=-2;
    bool previous_charging=false;

    // Same 60 x 20 body, terminal, palette and bottom offset as the watch face.
    void build(lv_obj_t* screen){
        auto* container=lv_obj_create(screen);
        lv_obj_set_size(container,70,20);
        lv_obj_set_style_bg_opa(container,LV_OPA_TRANSP,0);
        lv_obj_set_style_border_width(container,0,0);
        lv_obj_set_style_pad_all(container,0,0);
        lv_obj_clear_flag(container,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        lv_obj_align(container,LV_ALIGN_BOTTOM_MID,0,-10);
        auto* body=lv_obj_create(container);
        lv_obj_set_pos(body,0,0);lv_obj_set_size(body,60,20);
        lv_obj_set_style_bg_color(body,lv_color_black(),0);
        lv_obj_set_style_bg_opa(body,LV_OPA_COVER,0);
        lv_obj_set_style_border_color(body,lv_color_white(),0);
        lv_obj_set_style_border_width(body,2,0);
        lv_obj_set_style_radius(body,4,0);
        lv_obj_set_style_pad_all(body,0,0);
        lv_obj_clear_flag(body,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        fill=lv_obj_create(body);
        lv_obj_set_pos(fill,0,0);lv_obj_set_size(fill,0,16);
        lv_obj_set_style_bg_opa(fill,LV_OPA_COVER,0);
        lv_obj_set_style_border_width(fill,0,0);
        lv_obj_set_style_radius(fill,2,0);
        lv_obj_set_style_pad_all(fill,0,0);
        lv_obj_clear_flag(fill,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        label=lv_label_create(body);
        lv_obj_set_style_text_color(label,lv_color_white(),0);
        lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
        lv_label_set_text(label,"--");
        lv_obj_center(label);
        nub=lv_obj_create(container);
        lv_obj_set_pos(nub,60,5);lv_obj_set_size(nub,10,10);
        lv_obj_set_style_bg_color(nub,lv_color_white(),0);
        lv_obj_set_style_bg_opa(nub,LV_OPA_COVER,0);
        lv_obj_set_style_border_width(nub,0,0);
        lv_obj_set_style_radius(nub,2,0);
        lv_obj_set_style_pad_all(nub,0,0);
        lv_obj_clear_flag(nub,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        leaf.build(container,body,nub);
    }
    void refresh(){
        leaf.refresh();
        if(!label)return;
        const auto cached=status_cache_snapshot();
        const int pct=cached.battery_valid?(cached.battery_percent<0?0:cached.battery_percent>100?100:cached.battery_percent):-1;
        const bool charging=cached.battery_valid&&cached.charging;
        if(pct==previous_pct&&charging==previous_charging)return;
        previous_pct=pct;previous_charging=charging;
        const auto color=lv_color_hex(pct>=51?0x116611:pct>=35?0x997700:pct>=15?0x992222:0x550000);
        lv_obj_set_width(fill,pct<0?0:pct*56/100);
        lv_obj_set_style_bg_color(fill,color,0);
        lv_obj_set_style_bg_color(nub,pct<0?lv_color_white():color,0);
        if(pct<0)lv_label_set_text(label,"--");
        else if(charging)lv_label_set_text_fmt(label,"%d%% " LV_SYMBOL_CHARGE,pct);
        else lv_label_set_text_fmt(label,"%d%%",pct);
    }
};
