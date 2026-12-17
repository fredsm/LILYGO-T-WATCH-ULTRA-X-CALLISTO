#pragma once
#include <lvgl.h>

// Maps uses a dark palette independently of the active LVGL theme. Style
// both the selector and the detached popup, including its selected row.
inline void map_style_dropdown(lv_obj_t* dropdown){
    const auto text=lv_color_hex(0xF1F6FA);
    const auto border=lv_color_hex(0x56798B);
    lv_obj_set_style_bg_color(dropdown,lv_color_hex(0x152B39),LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dropdown,LV_OPA_COVER,LV_PART_MAIN);
    lv_obj_set_style_bg_color(dropdown,lv_color_hex(0x254557),LV_PART_MAIN|LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(dropdown,lv_color_hex(0x254557),LV_PART_MAIN|LV_STATE_CHECKED);
    lv_obj_set_style_text_color(dropdown,text,LV_PART_MAIN);
    lv_obj_set_style_text_color(dropdown,text,LV_PART_MAIN|LV_STATE_PRESSED);
    lv_obj_set_style_text_color(dropdown,text,LV_PART_MAIN|LV_STATE_CHECKED);
    lv_obj_set_style_text_color(dropdown,text,LV_PART_INDICATOR);
    lv_obj_set_style_text_font(dropdown,&lv_font_montserrat_16,LV_PART_MAIN);
    lv_obj_set_style_border_color(dropdown,border,LV_PART_MAIN);
    lv_obj_set_style_border_width(dropdown,1,LV_PART_MAIN);
    lv_obj_set_style_radius(dropdown,8,LV_PART_MAIN);
    if(auto* list=lv_dropdown_get_list(dropdown)){
        lv_obj_set_style_bg_color(list,lv_color_hex(0x152B39),LV_PART_MAIN);
        lv_obj_set_style_bg_opa(list,LV_OPA_COVER,LV_PART_MAIN);
        lv_obj_set_style_text_color(list,text,LV_PART_MAIN);
        lv_obj_set_style_text_font(list,&lv_font_montserrat_16,LV_PART_MAIN);
        lv_obj_set_style_border_color(list,border,LV_PART_MAIN);
        lv_obj_set_style_border_width(list,1,LV_PART_MAIN);
        lv_obj_set_style_radius(list,8,LV_PART_MAIN);
        const lv_style_selector_t states[]={LV_STATE_DEFAULT,LV_STATE_CHECKED,LV_STATE_PRESSED,LV_STATE_CHECKED|LV_STATE_PRESSED};
        for(auto state:states){
            const auto part=lv_style_selector_t(LV_PART_SELECTED|state);
            lv_obj_set_style_bg_color(list,lv_color_hex(0x20634E),part);
            lv_obj_set_style_bg_opa(list,LV_OPA_COVER,part);
            lv_obj_set_style_text_color(list,text,part);
            lv_obj_set_style_text_font(list,&lv_font_montserrat_16,part);
        }
    }
}
