#include "config_backup.h"
#include "car_screen.h"
#include "map_screen.h"
#include "panel_screen_share.h"
#include "panel_api.h"
#include "memory_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "onboarding.h"
#include "vault_screen.h"
#include "idwallet_screen.h"
#include "webpanel_screen.h"
#include "sd_manager_screen.h"
#include "encryption_screen.h"
#include "usb_sd_screen.h"
#include "wifi_screen.h"
#include "nfc_saved_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_memory_screen.h"
#include "nfc_write_screen.h"
#include "nfc_screen.h"
#include "nfc_diagnostics_screen.h"
#include "mifare_screen.h"
#include "channels_screen.h"
#include "evil_twin_screen.h"
#include "deauther_screen.h"
#include "wpa3_sae_screen.h"
#include "arp_mitm_screen.h"
#include "ble_spoof_screen.h"
#include "rid_spoof_screen.h"
#include "badusb_screen.h"
#include "mouse_screen.h"
#include "bluetooth_screen.h"
#include "calmati_remote_screen.h"
#include "calmati_targets_screen.h"
#include "calmati_result_screen.h"
#include "watch_display_geometry.h"
#include "webpanel.h"
#include <Arduino.h>
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include <cstdio>
#include <cstring>
#include <new>

PanelFrame::~PanelFrame(){tw_memory::release(MemoryOwner::Panel,allocation,allocated);}
namespace {
constexpr uint32_t idle_ms=90000, min_frame_ms=850, frame_valid_ms=30000;
bool enabled=false,have_capture=false,physical_down=false,refresh_after_input=false;
uint32_t last=0,captured=0,serial=0,frame_hash=0,last_physical=0;
bool physical_seen=false;
uint32_t frame_interval_ms=min_frame_ms;
unsigned frame_scale=0;
lv_obj_t* frame_screen=nullptr;
struct Gesture {bool active=false,pressed=false;int x=0,y=0,x2=0,y2=0;uint32_t start=0;lv_obj_t* screen=nullptr;} gesture;
PanelReply response(int status,const char* msg){PanelReply r;r.status=status;r.body="{\"message\":\"";r.body+=msg;r.body+="\"}";return r;}
bool visible_keyboard(lv_obj_t* obj){
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(obj,&lv_keyboard_class))return true;
    for(uint32_t i=0;i<lv_obj_get_child_count(obj);++i)if(visible_keyboard(lv_obj_get_child(obj,i)))return true;
    return false;
}
bool content_safe(){
    if(power_screen_off()||power_screen_locked()||power_shutting_down()||
       pin_lock_active()||pin_settings_is_active()||pin_challenge_is_active()||onboarding_screen_is_active())return false;
    if(car_screen_history_visible()||map_screen_car_history_visible()||config_backup_screen_is_active()||vault_screen_is_active()||(idwallet_screen_is_active()&&!idwallet_screen_capture_allowed())||webpanel_screen_is_active()||
       sd_manager_screen_is_active()||encryption_screen_is_active()||usb_sd_screen_is_active()||wifi_screen_is_active()||nfc_saved_screen_is_active()||nfc_emulator_screen_is_active()||
       nfc_memory_screen_is_active()||nfc_write_screen_is_active()||nfc_screen_is_active()||nfc_diagnostics_screen_is_active()||mifare_screen_is_active()||
       channels_screen_is_active()||evil_twin_screen_is_active()||deauther_screen_is_active()||
       wpa3_sae_screen_is_active()||arp_mitm_screen_is_active()||ble_spoof_screen_is_active()||
       rid_spoof_screen_is_active()||badusb_screen_is_active()||mouse_screen_is_active()||bluetooth_screen_pairing_visible()||
       calmati_remote_screen_is_active()||calmati_targets_screen_is_active()||calmati_result_screen_is_active())return false;
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_foreground_screen_active())return false;
#endif
    auto* screen=lv_screen_active();
    return screen&&!visible_keyboard(screen)&&!visible_keyboard(lv_layer_top())&&
        lv_obj_get_child_count(lv_layer_top())==0&&lv_obj_get_child_count(lv_layer_sys())==0;
}
bool safe(){return webpanel_is_running()&&content_safe();}
void invalidate(){frame_screen=nullptr;}
bool number(const char*& p,unsigned max,unsigned& out){
    out=0;if(*p<'0'||*p>'9')return false;
    do{unsigned digit=unsigned(*p++-'0');if(digit>max||out>(max-digit)/10)return false;out=out*10+digit;}while(*p>='0'&&*p<='9');
    return true;
}
bool current(unsigned id){return frame_screen&&frame_screen==lv_screen_active()&&id==serial&&millis()-captured<frame_valid_ms;}
void cancel_gesture(lv_indev_t* input){if(gesture.pressed&&input)lv_indev_wait_release(input);gesture={};}
// PackBits-style RGB565 pixels. Run packets: high bit + (count-1), one
// two-byte pixel. Literal packets: (count-1), count two-byte pixels.
// A half-resolution snapshot fits in the first quarter of the native
// allocation; encode into unused tail space, never allocating another buffer.
// Abort when compression cannot save at least 12.5% of the wire bytes.
size_t pack565(const uint8_t* src,size_t pixels,uint8_t* dst,size_t limit){
    auto equal=[&](size_t a,size_t b){return src[2*a]==src[2*b]&&src[2*a+1]==src[2*b+1];};
    size_t i=0,out=0;
    while(i<pixels){
        size_t run=1;
        while(run<128&&i+run<pixels&&equal(i,i+run))++run;
        if(run>=3){
            if(limit-out<3)return 0;
            dst[out++]=uint8_t(0x80|(run-1));dst[out++]=src[2*i];dst[out++]=src[2*i+1];i+=run;
        }else{
            const size_t begin=i;i+=run;
            while(i<pixels&&i-begin<128){
                if(i+2<pixels&&equal(i,i+1)&&equal(i,i+2))break;
                ++i;
            }
            const size_t count=i-begin,bytes=count*2;
            if(limit-out<1+bytes)return 0;
            dst[out++]=uint8_t(count-1);memcpy(dst+out,src+2*begin,bytes);out+=bytes;
        }
    }
    return out;
}
PanelReply capture(unsigned scale,unsigned known=0,bool packed=false){
    const uint32_t now=millis();
    if(physical_down||gesture.active)return response(409,"Input in progress");
    if(physical_seen&&uint32_t(millis()-last_physical)<500)return response(429,"Waiting for local scrolling");
    if(have_capture&&now-captured<frame_interval_ms&&!refresh_after_input)return response(429,"Wait before refreshing");
    refresh_after_input=false;
#ifndef TWATCH_SIMULATOR
    if(tw_memory::largest_internal()<16*1024||heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<24*1024)return response(503,"Screen capture paused: low internal memory");
#endif
    auto* screen=lv_screen_active();
    const unsigned w=WATCH_DISPLAY_WIDTH,h=WATCH_DISPLAY_HEIGHT;
    lv_obj_update_layout(screen);
    if(lv_obj_get_width(screen)!=int(w)||lv_obj_get_height(screen)!=int(h))return response(503,"Unsupported display geometry");
    std::unique_ptr<PanelFrame> frame(new(std::nothrow)PanelFrame);
    if(!frame)return response(503,"Not enough memory");
    const unsigned stride=lv_draw_buf_width_to_stride(w,LV_COLOR_FORMAT_RGB565);
    frame->allocated=size_t(stride)*h+LV_DRAW_BUF_ALIGN;
    // Reject capture before allocating if a contiguous snapshot cannot fit.
#ifndef TWATCH_SIMULATOR
    if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<frame->allocated+64*1024)return response(503,"Screen capture paused: low PSRAM");
#endif
    frame->allocation=tw_memory::allocate(MemoryOwner::Panel,frame->allocated);
    if(!frame->allocation)return response(503,"Not enough PSRAM");
    frame->pixels=static_cast<uint8_t*>(lv_draw_buf_align(frame->allocation,LV_COLOR_FORMAT_RGB565));
    lv_draw_buf_t draw{};
    if(lv_draw_buf_init(&draw,w,h,LV_COLOR_FORMAT_RGB565,stride,frame->pixels,stride*h)!=LV_RESULT_OK||
       lv_snapshot_take_to_draw_buf(screen,LV_COLOR_FORMAT_RGB565,&draw)!=LV_RESULT_OK||
       draw.header.w!=w||draw.header.h!=h||draw.header.stride!=stride)return response(503,"Capture unavailable");
    if(!content_safe())return response(403,"Screen privacy changed during capture");
    frame->width=w;frame->height=h;frame->stride=stride;frame->bytes=size_t(stride)*h;
    // Hash RGB565 words while reducing, avoiding a second PSRAM pass over
    // the reduced image. Full-resolution rows may have alignment padding.
    uint32_t hash=2166136261u;
    if(scale==2){const unsigned dw=(w+1)/2,dh=(h+1)/2;
        for(unsigned y=0;y<dh;++y){
            const uint8_t* src=frame->pixels+size_t(y*2)*stride;
            uint8_t* dst=frame->pixels+size_t(y)*dw*2;
            for(unsigned x=0;x<dw;++x){
                const uint8_t lo=src[x*4],hi=src[x*4+1];
                dst[x*2]=lo;dst[x*2+1]=hi;
                hash=(hash^(uint32_t(lo)|(uint32_t(hi)<<8)))*16777619u;
            }
        }
        frame->width=dw;frame->height=dh;frame->stride=dw*2;frame->bytes=size_t(dw)*dh*2;
    }else{
        for(unsigned y=0;y<h;++y){
            const uint8_t* row=frame->pixels+size_t(y)*stride;
            for(unsigned x=0;x<w;++x)hash=(hash^(uint32_t(row[2*x])|(uint32_t(row[2*x+1])<<8)))*16777619u;
        }
    }
    const bool unchanged=known&&known==serial&&frame_screen==screen&&frame_scale==scale&&frame_hash==hash;
    frame_hash=hash;frame_scale=scale;
    if(unchanged){const uint32_t elapsed=millis()-now;frame_interval_ms=elapsed>1666?5000:(elapsed*3>min_frame_ms?elapsed*3:min_frame_ms);captured=millis();last=captured;have_capture=true;PanelReply r;r.status=204;r.type="text/plain";return r;}
    if(packed&&scale==2){
        const size_t raw=frame->bytes,capacity=size_t(stride)*h;
        const size_t max_packed=raw-raw/8;
        if(capacity>=raw+max_packed){
            uint8_t* output=frame->pixels+raw;
            const size_t bytes=pack565(frame->pixels,raw/2,output,max_packed);
            if(bytes){frame->pixels=output;frame->bytes=bytes;frame->packed=true;}
        }
    }
    frame->capture_ms=millis()-now;
    frame_interval_ms=frame->capture_ms>1666?5000:(frame->capture_ms*3>min_frame_ms?frame->capture_ms*3:min_frame_ms);
    if(++serial==0)++serial;
    frame->id=serial;frame_screen=screen;captured=millis();have_capture=true;last=captured;
    PanelReply r;r.type="application/octet-stream";r.frame=std::move(frame);return r;
}
}
bool panel_screen_content_safe(){return content_safe();}
void panel_screen_close(){enabled=false;invalidate();have_capture=false;frame_interval_ms=min_frame_ms;refresh_after_input=false;if(!gesture.pressed)gesture={};}
void panel_screen_tick(){
    if(enabled&&(!webpanel_is_running()||pin_lock_active()||power_shutting_down()||millis()-last>=idle_ms))panel_screen_close();
    if(frame_screen&&(frame_screen!=lv_screen_active()||millis()-captured>=frame_valid_ms||power_screen_off()||power_screen_locked()))invalidate();
}
void panel_screen_physical_input(){physical_seen=true;last_physical=millis();invalidate();if(gesture.active)enabled=false;}
void panel_screen_pointer(lv_indev_t* input,lv_indev_data_t* data){
    const bool was_down=physical_down;
    physical_down=data->state==LV_INDEV_STATE_PRESSED;
    if(physical_down||was_down){physical_seen=true;last_physical=millis();}
    if(physical_down){invalidate();cancel_gesture(input);return;}
    if(!gesture.active)return;
    if(!enabled||!safe()||gesture.screen!=lv_screen_active()){cancel_gesture(input);return;}
    const bool swipe=gesture.x!=gesture.x2||gesture.y!=gesture.y2;
    const uint32_t elapsed=millis()-gesture.start;
    const uint32_t duration=swipe?240:65;
    if(elapsed>=duration&&gesture.pressed){data->point={gesture.x2,gesture.y2};data->state=LV_INDEV_STATE_RELEASED;gesture={};return;}
    // Deliver at least one press even if the UI was briefly busy.
    uint32_t t=gesture.pressed?elapsed:0;if(t>duration)t=duration;
    data->point={gesture.x+(gesture.x2-gesture.x)*int(t)/int(duration),gesture.y+(gesture.y2-gesture.y)*int(t)/int(duration)};
    data->state=LV_INDEV_STATE_PRESSED;gesture.pressed=true;
}
PanelReply panel_screen_dispatch(bool post,const char* path,const std::string& body){
    panel_screen_tick();
    if(post&&!strcmp(path,"/api/screen/stop")&&body.empty()){panel_screen_close();return response(200,"Sharing stopped");}
    if(post&&!strcmp(path,"/api/screen/start")&&body.empty()){
        if(pin_lock_active()||power_screen_locked())return response(403,"Unlock watch locally");
        if(gesture.active)return response(409,"Wait for input release");
        enabled=true;last=millis();invalidate();refresh_after_input=false;return response(200,"Sharing started");
    }
    if(!enabled)return response(403,"Start sharing first");
    if(post&&!strcmp(path,"/api/screen/wake")&&body.empty()){
        if(pin_lock_active()||power_screen_locked()||power_shutting_down()||!power_screen_off())return response(409,"Only a sleeping unlocked display can be woken");
        invalidate();last=millis();screenon();refresh_after_input=true;return response(200,"Display woken");
    }
    if(post&&!strcmp(path,"/api/screen/leave-setup")&&body.empty()&&webpanel_screen_is_active()&&!pin_lock_active()&&!power_screen_off()&&!power_screen_locked()&&!physical_down&&!gesture.active){invalidate();last=millis();panel_screen_button('h');refresh_after_input=true;return response(200,"Returned home");}
    if(!safe()){invalidate();return response(403,"Protected screen or display asleep; navigate locally");}
    if(!post&&body.empty()){
        if(!strcmp(path,"/api/screen/frame"))return capture(1);
        if(!strcmp(path,"/api/screen/frame/2"))return capture(2);
        if(!strncmp(path,"/api/screen/frame/",18)){
            const char* p=path+18;unsigned scale=0,known=0;
            if(number(p,2,scale)&&(scale==1||scale==2)&&*p=='/'&&number(++p,UINT32_MAX,known)){
                if(!*p&&known)return capture(scale,known);
                if(scale==2&&!strcmp(p,"/rle"))return capture(scale,known,true);
            }
            return response(400,"Invalid frame request");
        }
    }
    if(post&&!strcmp(path,"/api/screen/input")){
        unsigned id=0,x=0,y=0,x2=0,y2=0;
        const char* p=body.c_str();
        if(body.size()>64||!number(p,UINT32_MAX,id)||*p++!=' '||!*p)return response(400,"Invalid input");
        const char action=*p++;
        if(!current(id)||physical_down||gesture.active)return response(409,"Refresh screen before input");
        if(action=='b'||action=='p'||action=='h'){
            if(*p)return response(400,"Invalid button");
            invalidate();last=millis();panel_screen_button(action);refresh_after_input=true;return response(200,"Button accepted");
        }
        if(action!='t'&&action!='s')return response(400,"Invalid gesture");
        if(*p++!=' '||!number(p,WATCH_DISPLAY_WIDTH-1,x)||*p++!=' '||!number(p,WATCH_DISPLAY_HEIGHT-1,y)||
           *p++!=' '||!number(p,WATCH_DISPLAY_WIDTH-1,x2)||*p++!=' '||!number(p,WATCH_DISPLAY_HEIGHT-1,y2)||*p||
           !watch_display_contains(x,y)||!watch_display_contains(x2,y2)||(action=='t'&&(x!=x2||y!=y2)))return response(400,"Invalid coordinates");
        invalidate();last=millis();gesture.active=true;gesture.pressed=false;gesture.x=int(x);gesture.y=int(y);gesture.x2=int(x2);gesture.y2=int(y2);gesture.start=last;gesture.screen=lv_screen_active();refresh_after_input=true;power_note_activity(last);
        return response(200,"Gesture accepted");
    }
    return response(404,"Unknown screen request");
}
