#pragma once
#include "radio_control.h"
#include <lvgl.h>

inline lv_obj_t* radio_mode_selector(lv_obj_t* parent,RadioKind kind){
    auto* obj=lv_dropdown_create(parent);
    lv_dropdown_set_options(obj,"Mode: Auto\nMode: On\nMode: Off");
    lv_dropdown_set_selected(obj,static_cast<unsigned>(radio_mode(kind)));
    lv_obj_set_style_text_font(obj,&lv_font_montserrat_16,0);
    lv_obj_add_event_cb(obj,[](lv_event_t* e){
        auto* target=static_cast<lv_obj_t*>(lv_event_get_target(e));
        auto k=static_cast<RadioKind>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
        radio_control_set_mode(k,static_cast<RadioMode>(lv_dropdown_get_selected(target)));
        lv_dropdown_set_selected(target,static_cast<unsigned>(radio_mode(k)));
    },LV_EVENT_VALUE_CHANGED,reinterpret_cast<void*>(static_cast<uintptr_t>(kind)));
    return obj;
}
inline void radio_mode_refresh(lv_obj_t* obj,RadioKind kind){
    if(!obj)return;
    if(lv_dropdown_get_selected(obj)!=static_cast<unsigned>(radio_mode(kind)))
        lv_dropdown_set_selected(obj,static_cast<unsigned>(radio_mode(kind)));
    if(radio_control_pending(kind))lv_obj_add_state(obj,LV_STATE_DISABLED);
    else lv_obj_clear_state(obj,LV_STATE_DISABLED);
}
