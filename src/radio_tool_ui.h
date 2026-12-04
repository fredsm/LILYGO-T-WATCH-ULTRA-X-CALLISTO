#pragma once
#include <lvgl.h>
#include "subghz_manager.h"

// Shared UI look and packet controls, separate tool instances and profiles.
class RadioToolUI {
public:
    explicit RadioToolUI(bool lora):lora_(lora){}
    void create();
    enum Page {Home, Rx, Tx, Monitor, Settings, Info};
    void show(Page page=Home);
    void stop();
    bool active() const;
    bool back();
private:
    bool lora_;
    Page page_=Home;
    lv_obj_t *scr_=nullptr,*home_=nullptr,*operation_=nullptr,*settings_=nullptr,*info_=nullptr;
    lv_obj_t *status_=nullptr,*details_=nullptr,*heading_=nullptr,*action_=nullptr,*payload_=nullptr,*keyboard_=nullptr,*owner_label_=nullptr,*format_=nullptr,*meter_=nullptr;
    lv_obj_t *freq_=nullptr,*sf_=nullptr,*bw_=nullptr,*cr_=nullptr,*br_=nullptr,*dev_=nullptr,*rbw_=nullptr,*mod_=nullptr,*power_=nullptr;
    uint32_t samples_=0,high_=0;
    float min_=0,max_=0,mean_=0,base_=0;
    bool sent_=false;
    SubGhzOwner owner() const {return lora_?SubGhzOwner::LoRa:SubGhzOwner::SubGhz;}
    const char* name() const {return lora_?"LoRa Radio":"Sub-GHz Radio";}
    void open(Page);
    void run();
    void tick();
    bool begin();
    static void event(lv_event_t*);
    static void timer(lv_timer_t*);
};
