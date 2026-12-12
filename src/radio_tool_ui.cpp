#include "screen_owner.h"
#include "radio_tool_ui.h"
#include "band_scanner_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include "spi_bus_manager.h"
#include <LilyGoLib.h>
#include <stdlib.h>
#include <initializer_list>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
namespace {
lv_obj_t* label(lv_obj_t* p,const char* t,int x,int y,int w=350){
    auto* l=lv_label_create(p);lv_label_set_text(l,t);lv_obj_set_width(l,w);
    lv_obj_set_pos(l,x,y);lv_obj_set_style_text_color(l,lv_color_hex(0x65e6b3),0);
    lv_obj_set_style_text_font(l,&lv_font_montserrat_20,0);return l;
}
lv_obj_t* button(lv_obj_t* p,const char* title,int x,int y,int w,int h,lv_event_cb_t cb,void* user){
    auto* b=lv_btn_create(p);lv_obj_set_size(b,w,h);lv_obj_set_pos(b,x,y);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x16473f),0);
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,user);return b;
}
lv_obj_t* panel(lv_obj_t* p){
    auto* v=lv_obj_create(p);lv_obj_set_size(v,410,430);lv_obj_set_pos(v,0,60);
    lv_obj_set_style_bg_opa(v,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(v,0,0);
    lv_obj_set_style_pad_all(v,0,0);lv_obj_clear_flag(v,LV_OBJ_FLAG_SCROLLABLE);return v;
}
lv_obj_t* dropdown(lv_obj_t* p,const char* field,const char* options,int y){
    label(p,field,28,y+6,175);auto* d=lv_dropdown_create(p);lv_dropdown_set_options(d,options);
    lv_obj_set_size(d,190,42);lv_obj_set_pos(d,192,y);return d;
}
void text(lv_obj_t* b,const char* t){lv_label_set_text(lv_obj_get_child(b,0),t);}
}
void RadioToolUI::create(){
    scr_=owned_screen_create(name(),name());lv_obj_set_style_bg_color(scr_,lv_color_black(),0);
    lv_obj_clear_flag(scr_,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr_,[](lv_event_t* e){static_cast<RadioToolUI*>(lv_event_get_user_data(e))->stop();},LV_EVENT_SCREEN_UNLOADED,this);
    auto* title=label(scr_,name(),0,10,410);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_font(title,&lv_font_montserrat_28,0);
    home_=panel(scr_);operation_=panel(scr_);settings_=panel(scr_);info_=panel(scr_);
    auto add=[&](lv_obj_t* parent,const char* t,int x,int y,int w,int h){return button(parent,t,x,y,w,h,event,this);};
    owner_label_=label(home_,"SX1262 / 915 MHz hardware",35,12);
    add(home_,lora_?"LoRa RX":"FSK / GFSK RX",22,57,175,68);
    add(home_,lora_?"LoRa TX":"FSK / GFSK TX",212,57,175,68);
    add(home_,lora_?"LoRa Monitor":"RF Monitor",22,139,175,68);
    if(!lora_)add(home_,"Band Scanner",212,139,175,68);
    add(home_,"Settings",22,221,175,68);add(home_,"Radio Info",212,221,175,68);
    add(home_,"BACK",100,340,210,50);
    heading_=label(operation_,"",30,8);
    status_=label(operation_,"",30,50);
    details_=label(operation_,"",30,88);
    lv_label_set_long_mode(details_,LV_LABEL_LONG_WRAP);
    meter_=lv_bar_create(operation_);lv_obj_set_pos(meter_,30,215);lv_obj_set_size(meter_,350,20);
    lv_bar_set_range(meter_,-130,-30);
    format_=lv_dropdown_create(operation_);lv_dropdown_set_options(format_,"Text\nHex");lv_obj_set_pos(format_,30,175);lv_obj_set_size(format_,130,42);
    payload_=lv_textarea_create(operation_);lv_obj_set_pos(payload_,30,225);lv_obj_set_size(payload_,350,48);
    lv_textarea_set_one_line(payload_,true);lv_textarea_set_max_length(payload_,96);
    lv_textarea_set_placeholder_text(payload_,"Your test packet (32 bytes)");
    action_=add(operation_,"START",25,285,175,55);
    add(operation_,"BACK",215,285,170,55);
    keyboard_=watch_keyboard_create(scr_,KeyboardProfile::Compact);
    lv_obj_add_event_cb(payload_,[](lv_event_t* e){
        auto* self=static_cast<RadioToolUI*>(lv_event_get_user_data(e));
        lv_keyboard_set_mode(self->keyboard_,LV_KEYBOARD_MODE_TEXT_LOWER);
        watch_keyboard_show(self->keyboard_,self->payload_);
    },LV_EVENT_FOCUSED,this);
    lv_obj_add_event_cb(keyboard_,[](lv_event_t* e){
        auto* self=static_cast<RadioToolUI*>(lv_event_get_user_data(e));watch_keyboard_hide(self->keyboard_);
    },LV_EVENT_READY,this);
    lv_obj_add_event_cb(keyboard_,[](lv_event_t* e){
        auto* self=static_cast<RadioToolUI*>(lv_event_get_user_data(e));watch_keyboard_hide(self->keyboard_);
    },LV_EVENT_CANCEL,this);
    label(settings_,"Frequency MHz",28,16,175);
    freq_=lv_textarea_create(settings_);lv_obj_set_pos(freq_,192,10);lv_obj_set_size(freq_,190,42);
    lv_textarea_set_one_line(freq_,true);lv_textarea_set_max_length(freq_,8);
    lv_textarea_set_accepted_chars(freq_,"0123456789.");lv_textarea_set_placeholder_text(freq_,"915");lv_textarea_set_text(freq_,"915");
    lv_obj_add_event_cb(freq_,[](lv_event_t* e){
        auto* self=static_cast<RadioToolUI*>(lv_event_get_user_data(e));
        lv_keyboard_set_mode(self->keyboard_,LV_KEYBOARD_MODE_NUMBER);
        watch_keyboard_show(self->keyboard_,self->freq_);
    },LV_EVENT_FOCUSED,this);
    if(lora_){
        sf_=dropdown(settings_,"Spreading factor","7\n8\n9\n10\n11\n12",60);
        bw_=dropdown(settings_,"Bandwidth kHz","125\n250\n500",110);
        cr_=dropdown(settings_,"Coding rate","4/5\n4/6\n4/7\n4/8",160);
    }else{
        mod_=dropdown(settings_,"Modulation","FSK\nGFSK BT 0.5",60);
        br_=dropdown(settings_,"Bitrate kbps","4.8\n9.6\n19.2\n38.4",110);
        dev_=dropdown(settings_,"Deviation kHz","10\n5\n20\n40",160);
        rbw_=dropdown(settings_,"RX BW kHz","156.2\n58.6\n117.3\n234.3\n467",210);
    }
    power_=dropdown(settings_,"TX power dBm","2\n5\n10",260);
    add(settings_,"BACK",100,340,210,50);
    label(info_,"SX1262 • Single shared radio",30,20);
    label(info_,lora_?"LoRa packet mode\nPrivate sync word 0x12\nCRC enabled; 8 symbol preamble":
        "FSK and GFSK packet modes\nNo native OOK/ASK\nRSSI scan is not SDR",30,65);
    label(info_,"TX: native 915 MHz band only\nUse authorized test endpoints.\nOff-band RX: experimental.\nStop Mesh / Pager before use.",30,190);
    add(info_,"BACK",100,340,210,50);
    watch_keyboard_hide(keyboard_);open(Home);
    lv_timer_create(timer,150,this);
}
bool RadioToolUI::active() const{return scr_&&lv_screen_active()==scr_;}
void RadioToolUI::show(){if(!tool_policy_enabled(name()))return;open(Home);lv_scr_load(scr_);}
void RadioToolUI::stop(){subghz_release(owner());if(keyboard_)watch_keyboard_hide(keyboard_);}
bool RadioToolUI::back(){
    if(!active())return false;
    if(page_==Home){stop();tools_screen_show();}else open(Home);
    return true;
}
void RadioToolUI::open(Page next){
    stop();page_=next;sent_=false;samples_=high_=0;
    for(auto* p:{home_,operation_,settings_,info_})lv_obj_add_flag(p,LV_OBJ_FLAG_HIDDEN);
    auto* p=next==Home?home_:next==Settings?settings_:next==Info?info_:operation_;
    lv_obj_clear_flag(p,LV_OBJ_FLAG_HIDDEN);
    if(p==operation_){
        lv_label_set_text(heading_,next==Rx?"Packet receive":next==Tx?"Single test packet":lora_?"LoRa packet monitor":"RF interference monitor");
        lv_label_set_text(status_,"Stopped");lv_label_set_text(details_,next==Tx?"Enter text or hex, then tap SEND once.":"Tap START to acquire the radio.");
        for(auto* field:{payload_,format_}){
            if(next==Tx)lv_obj_clear_flag(field,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(field,LV_OBJ_FLAG_HIDDEN);
        }
        if(next==Monitor&&!lora_)lv_obj_clear_flag(meter_,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(meter_,LV_OBJ_FLAG_HIDDEN);
        text(action_,next==Tx?"SEND":"START");
    }
}
bool RadioToolUI::begin(){
    if(!tool_policy_enabled(name()))return false;
    static const float bws[]={125,250,500},
        rates[]={4.8f,9.6f,19.2f,38.4f},devs[]={10,5,20,40},rbws[]={156.2f,58.6f,117.3f,234.3f,467};
    static const int powers[]={2,5,10};
    const char* start=lv_textarea_get_text(freq_);char* end=nullptr;
    float f=strtof(start,&end);
    if(end==start||*end||!isfinite(f)||f<150||f>960){
        lv_label_set_text(status_,"Enter frequency 150-960 MHz");return false;
    }
    if(page_==Tx&&(f<903||f>927)){
        lv_label_set_text(status_,"TX limited to 903-927 MHz");return false;
    }
    int rc=subghz_begin(owner(),lora_,f,lora_?7+lv_dropdown_get_selected(sf_):7,
        lora_?bws[lv_dropdown_get_selected(bw_)]:125,lora_?5+lv_dropdown_get_selected(cr_):5,
        lora_?4.8f:rates[lv_dropdown_get_selected(br_)],lora_?10:devs[lv_dropdown_get_selected(dev_)],
        lora_?156.2f:(page_==Monitor?467:rbws[lv_dropdown_get_selected(rbw_)]),
        !lora_&&lv_dropdown_get_selected(mod_)!=0,powers[lv_dropdown_get_selected(power_)]);
    if(rc){lv_label_set_text_fmt(status_,"Unavailable (%d): %s",rc,subghz_owner_name());return false;}
    return true;
}
void RadioToolUI::run(){
    if(page_==Tx){
        if(subghz_owns(owner())&&subghz_reading(owner()).transmitting)return;
        const char* p=lv_textarea_get_text(payload_);size_t n=strlen(p);
        uint8_t bytes[32]{};
        if(lv_dropdown_get_selected(format_)!=0){
            n=0;int high=-1;
            for(;*p;++p){
                unsigned char c=*p;if(isspace(c))continue;
                int nib=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
                if(nib<0||n==sizeof(bytes)){lv_label_set_text(status_,"Invalid hex or >32 bytes");return;}
                if(high<0)high=nib;else{bytes[n++]=(high<<4)|nib;high=-1;}
            }
            if(high>=0){lv_label_set_text(status_,"Use pairs of hex digits");return;}
        }else{
            if(n>sizeof(bytes)){lv_label_set_text(status_,"Maximum 32 bytes");return;}
            memcpy(bytes,p,n);
        }
        if(!n){lv_label_set_text(status_,"Enter a test payload first");return;}
        if(!begin())return;
        int rc=subghz_start_tx(owner(),bytes,n);
        if(rc){stop();lv_label_set_text_fmt(status_,"TX failed (%d)",rc);return;}
        sent_=true;lv_label_set_text(status_,"Transmitting...");return;
    }
    if(subghz_owns(owner())){stop();lv_label_set_text(status_,"Stopped");text(action_,"START");return;}
    if(begin()){samples_=high_=0;lv_label_set_text(status_,"Receiving");text(action_,"STOP");}
}
void RadioToolUI::tick(){
    if(!active()){if(subghz_owns(owner()))stop();return;}
    if(page_==Home){lv_label_set_text_fmt(owner_label_,"SX1262 / 915 MHz | %s",subghz_owner_name());return;}
    if(!subghz_owns(owner()))return;
    subghz_poll(owner());auto r=subghz_reading(owner());
    if(page_==Tx&&sent_&&!r.transmitting){
        sent_=false;stop();if(r.result)lv_label_set_text_fmt(status_,"TX error %d",r.result);else lv_label_set_text(status_,"Sent one packet");return;
    }
    if(page_==Monitor&&!lora_&&spi_bus_ui_ready(SpiClient::LoRa)){
        float v=radio.getRSSI(false);lv_bar_set_value(meter_,int(v),LV_ANIM_OFF);
        if(!samples_){min_=max_=mean_=base_=v;}else{
            if(v<min_)min_=v;if(v>max_)max_=v;mean_+=(v-mean_)/(samples_+1);
        }
        if(samples_<24)base_=mean_;
        ++samples_;if(samples_>24&&v-base_>15)++high_;else high_=0;
        lv_label_set_text(status_,samples_<24?"Calibrating...":high_>20?"HIGH INTERFERENCE":v-base_>8?"Elevated activity":"Quiet");
        lv_label_set_text_fmt(details_,"RSSI %.0f dBm\nBaseline %.0f dBm\nMin %.0f  Max %.0f\nAverage %.0f dBm",v,base_,min_,max_,mean_);
    }else if(page_!=Tx){
        lv_label_set_text_fmt(details_,"Packets: %lu\nRSSI %.0f dBm%s\n%s",(unsigned long)r.packets,r.rssi,lora_?" (LoRa)":"",r.payload);
        if(lora_)lv_label_set_text_fmt(status_,"SNR %.1f dB",r.snr);
    }
}
void RadioToolUI::timer(lv_timer_t* t){static_cast<RadioToolUI*>(lv_timer_get_user_data(t))->tick();}
void RadioToolUI::event(lv_event_t* e){
    auto* self=static_cast<RadioToolUI*>(lv_event_get_user_data(e));
    auto* b=static_cast<lv_obj_t*>(lv_event_get_target(e));const char* t=lv_label_get_text(lv_obj_get_child(b,0));
    if(!strcmp(t,"BACK"))self->back();
    else if(!strcmp(t,"Settings"))self->open(Settings);
    else if(!strcmp(t,"Radio Info"))self->open(Info);
    else if(!strcmp(t,"Band Scanner")){self->stop();band_scanner_screen_show();}
    else if(!strcmp(t,"LoRa RX")||!strcmp(t,"FSK / GFSK RX"))self->open(Rx);
    else if(!strcmp(t,"LoRa TX")||!strcmp(t,"FSK / GFSK TX"))self->open(Tx);
    else if(!strcmp(t,"RF Monitor")||!strcmp(t,"LoRa Monitor"))self->open(Monitor);
    else self->run();
}
