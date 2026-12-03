#pragma once
#include "radio_observation.h"
#include <lvgl.h>

// Shared per-tool configuration. Opening this overlay never starts hardware.
class RadioSelectionUi {
    lv_obj_t *panel_=nullptr,*checks_[4]{},*freq_=nullptr,*sf_=nullptr,*bw_=nullptr,*fsk_=nullptr,*sync_=nullptr;
    RadioSelection value_{};
    static void done(lv_event_t* e){
        auto* self=static_cast<RadioSelectionUi*>(lv_event_get_user_data(e));
        self->read();lv_obj_add_flag(self->panel_,LV_OBJ_FLAG_HIDDEN);
    }
    void read(){
        value_.wifi=lv_obj_has_state(checks_[0],LV_STATE_CHECKED);
        value_.ble=lv_obj_has_state(checks_[1],LV_STATE_CHECKED);
        value_.lora=lv_obj_has_state(checks_[2],LV_STATE_CHECKED);
        value_.fsk=lv_obj_has_state(checks_[3],LV_STATE_CHECKED);
        auto index=lv_dropdown_get_selected(freq_);
        value_.frequency=index==25?906.875f:903+index;
        value_.sf=7+lv_dropdown_get_selected(sf_);
        value_.bandwidth=125*(1<<lv_dropdown_get_selected(bw_));
        value_.gaussian=lv_dropdown_get_selected(fsk_)==0;
        value_.sync=lv_dropdown_get_selected(sync_)==0?0x12:0x34;
    }
    lv_obj_t* dropdown(const char* options,unsigned selected){
        auto* d=lv_dropdown_create(panel_);lv_dropdown_set_options(d,options);
        lv_dropdown_set_selected(d,selected);lv_obj_set_width(d,lv_pct(100));return d;
    }
public:
    const RadioSelection& value() const{return value_;}
    void hide(){if(panel_)lv_obj_add_flag(panel_,LV_OBJ_FLAG_HIDDEN);}
    void create(lv_obj_t* parent,RadioSelection initial=RadioSelection{}){
        value_=initial;
        panel_=lv_obj_create(parent);lv_obj_add_flag(panel_,LV_OBJ_FLAG_IGNORE_LAYOUT);lv_obj_set_size(panel_,lv_pct(100),lv_pct(100));lv_obj_center(panel_);
        lv_obj_set_style_bg_color(panel_,lv_color_black(),0);lv_obj_set_style_bg_opa(panel_,LV_OPA_COVER,0);
        lv_obj_set_style_pad_all(panel_,30,0);lv_obj_set_style_pad_row(panel_,6,0);
        lv_obj_set_flex_flow(panel_,LV_FLEX_FLOW_COLUMN);
        auto* title=lv_label_create(panel_);lv_label_set_text(title,"Receive radios");
        const char* labels[]={"WiFi","BLE","LoRa","Sub-GHz FSK/GFSK"};
        bool values[]={initial.wifi,initial.ble,initial.lora,initial.fsk};
        for(int i=0;i<4;++i){checks_[i]=lv_checkbox_create(panel_);lv_checkbox_set_text(checks_[i],labels[i]);if(values[i])lv_obj_add_state(checks_[i],LV_STATE_CHECKED);}
        auto* hint=lv_label_create(panel_);lv_label_set_text(hint,"SX1262: 915 MHz band, RX only");
        freq_=dropdown("903 MHz\n904 MHz\n905 MHz\n906 MHz\n907 MHz\n908 MHz\n909 MHz\n910 MHz\n911 MHz\n912 MHz\n913 MHz\n914 MHz\n915 MHz\n916 MHz\n917 MHz\n918 MHz\n919 MHz\n920 MHz\n921 MHz\n922 MHz\n923 MHz\n924 MHz\n925 MHz\n926 MHz\n927 MHz\n906.875 MHz",12);
        sf_=dropdown("LoRa SF7\nLoRa SF8\nLoRa SF9\nLoRa SF10\nLoRa SF11\nLoRa SF12",0);
        bw_=dropdown("LoRa BW 125 kHz\nLoRa BW 250 kHz\nLoRa BW 500 kHz",0);
        sync_=dropdown("LoRa private sync 0x12\nLoRa public sync 0x34",0);
        fsk_=dropdown("GFSK 4.8 kbps / 10 kHz dev\nFSK 4.8 kbps / 10 kHz dev",0);
        auto* info=lv_label_create(panel_);lv_obj_set_width(info,lv_pct(100));lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);
        lv_label_set_text(info,"LoRa CR 4/5. FSK RX BW 156.2 kHz. Selected modes alternate; only matching packets count.");
        auto* button=lv_button_create(panel_);lv_obj_set_width(button,lv_pct(100));
        auto* label=lv_label_create(button);lv_label_set_text(label,"Apply radios");lv_obj_center(label);
        lv_obj_add_event_cb(button,done,LV_EVENT_CLICKED,this);
        hide();
    }
    void show(){if(panel_){lv_obj_move_foreground(panel_);lv_obj_clear_flag(panel_,LV_OBJ_FLAG_HIDDEN);}}
};
