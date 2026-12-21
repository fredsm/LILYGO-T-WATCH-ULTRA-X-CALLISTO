#include "edge_navigation.h"
#include "map_screen.h"
#include "ui_scroll_tuning.h"
#include "panel_screen_share.h"
#include "edge_gesture.h"
#include "layout_config.h"
#include "onboarding.h"
#include "quick_controls_screen.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "gps_navigation_screen.h"
#ifdef TWATCH_SIMULATOR
#include "sim/startup.hpp"
#else
extern "C" bool twatch_i2c_touch_failed();
static bool second_down=false,pinch_owned=false;
static lv_point_t second_point{};
void twatch_second_contact(bool present,int16_t x,int16_t y){
    second_down=present;
    second_point={x,y};
}
#endif

namespace {
lv_indev_t* pointer=nullptr;
lv_indev_read_cb_t original_read=nullptr;
lv_obj_t* contact_screen=nullptr;
lv_obj_t* pressed_screen=nullptr;
lv_obj_t* pending_screen=nullptr;
bool (*navigate_action)(EdgeAction)=nullptr;
EdgeGesture gesture;
EdgeAction pending=EdgeAction::None;
bool down=false, dispatched=false;
bool stack_candidate=false,stack_swipe=false,stack_left=false,stack_pending=false;
lv_point_t stack_start{};
lv_point_t bottom_origin{}; // raw coordinates, before display rotation
bool bottom_moved=false;
uint32_t pending_at=0,retry_at=0;

bool allowed(){
#ifdef TWATCH_SIMULATOR
    if(sim::startup_active())return false;
#endif
    return !power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&
        !pin_lock_active()&&!onboarding_screen_is_active()&&!gps_track_reminder_visible();
}

void read_pointer(lv_indev_t* input,lv_indev_data_t* data){
    original_read(input,data);
#ifndef TWATCH_SIMULATOR
    // The vendor adapter reports a failed I2C read as release. Do not turn
    // that artificial release into a system navigation gesture.
    if(twatch_i2c_touch_failed()){
        if(pinch_owned)map_screen_pinch(false,{},{});
        pinch_owned=second_down=false;
        // Treat an I2C failure as a cancelled contact, never a tap.
        if(down)lv_indev_wait_release(input);
        gesture.reset();contact_screen=nullptr;pressed_screen=nullptr;down=false;
        pending=EdgeAction::None;stack_pending=false;stack_candidate=false;stack_swipe=false;return;
    }
    if(second_down||pinch_owned){
        auto* display=lv_indev_get_display(input);
        auto first=data->point,second=second_point;
        lv_display_rotate_point(display,&first);
        lv_display_rotate_point(display,&second);
        const bool pressed=data->state==LV_INDEV_STATE_PRESSED;
        if(map_screen_pinch(second_down&&pressed&&!quick_controls_screen_is_active()&&allowed()&&(!down||pressed_screen==lv_screen_active()),first,second)||pinch_owned){
            // Cancel any single-finger press. Do not deliver a tap or a system
            // swipe when the fingers lift at slightly different times.
            pinch_owned=pressed;
            if(pressed)lv_indev_wait_release(input);
            gesture.reset();down=false;contact_screen=pressed_screen=nullptr;
            pending=EdgeAction::None;stack_pending=stack_candidate=stack_swipe=false;
            return;
        }
    }
#endif
    panel_screen_pointer(input,data);
    auto* display=lv_indev_get_display(input);
    auto* active=lv_display_get_screen_active(display);
    const bool pressed=data->state==LV_INDEV_STATE_PRESSED;
    lv_point_t point=data->point;
    lv_display_rotate_point(display,&point); // same logical coordinates as LVGL
    // Any screen transition during an existing contact owns that contact
    // until physical release, including transitions triggered on the last
    // pressed sample. Do this before LVGL can hit-test the new screen.
    if(down&&active!=pressed_screen)lv_indev_wait_release(input);
    if(pressed&&!down){
        pressed_screen=active;
        pending=EdgeAction::None;stack_pending=false;stack_swipe=false;
        contact_screen=allowed()?active:nullptr;
        gesture.reset();
        // Edge-start horizontal swipes avoid stealing slider or list touches.
        const int width=lv_display_get_horizontal_resolution(display);
        stack_candidate=contact_screen&&!quick_controls_screen_is_active()&&layout_stack_active()&&(point.x<=45||point.x>=width-45);
        stack_start=point;
        if(contact_screen&&quick_controls_screen_is_active())
            gesture.begin_panel(point.x,point.y);
        else if(contact_screen)
            gesture.begin(point.x,point.y,lv_display_get_horizontal_resolution(display),
                lv_display_get_vertical_resolution(display));
        bottom_moved=false;
        if(gesture.bottom_candidate())bottom_origin=data->point;
    }else if(pressed){
        if(!allowed()||active!=contact_screen){
            if(gesture.bottom_candidate())lv_indev_wait_release(input);
            gesture.reset();stack_candidate=false;stack_swipe=false;
        }
        else if(stack_candidate){
            int dx=point.x-stack_start.x,dy=point.y-stack_start.y;
            int ax=dx<0?-dx:dx,ay=dy<0?-dy:dy;
            if(!stack_swipe&&ay>24&&ay>=ax){stack_candidate=false;}
            else if(!stack_swipe&&ax>=25&&ax>ay*2){
                stack_swipe=true;stack_left=dx<0;gesture.reset();lv_indev_wait_release(input);
            }
        }
        if(gesture.bottom_candidate()){
            const int dx=data->point.x-bottom_origin.x,dy=data->point.y-bottom_origin.y;
            if(dx>10||dx<-10||dy>10||dy<-10)bottom_moved=true;
        }
        if(!stack_swipe&&allowed()&&active==contact_screen&&gesture.move(point.x,point.y)){
            // This happens before the normal 35 px scroll threshold. LVGL
            // cancels its existing press on release, without firing CLICKED.
            lv_indev_wait_release(input);
        }
        // Let ordinary taps retain their press/release semantics, but do not
        // send ANY movement to the tool while system Home is a candidate.
        // LVGL sees the original position until the classifier either rejects
        // the gesture (normal tool drag resumes) or claims the entire contact.
        if(gesture.bottom_candidate())data->point=bottom_origin;
    }else if(down){
        if(gesture.bottom_candidate()){
            data->point=bottom_origin;
            // A short aborted swipe is not a tap merely because the tool saw
            // a stationary pointer. Keep ordinary taps (up to 10 px jitter).
            if(bottom_moved)lv_indev_wait_release(input);
        }
        const auto direction=gesture.finish();
        if(allowed()&&active==contact_screen&&stack_swipe&&layout_stack_active()){
            stack_pending=true;pending_screen=active;
        }else if(allowed()&&active==contact_screen&&direction!=EdgeGesture::Direction::None){
            pending=direction==EdgeGesture::Direction::Up?EdgeAction::Home:EdgeAction::QuickControls;
            pending_screen=active;
            pending_at=retry_at=lv_tick_get();dispatched=false;
        }
        contact_screen=nullptr;pressed_screen=nullptr;
    }
    down=pressed;
}
}

void edge_navigation_install(lv_obj_t* home,bool (*navigate)(EdgeAction)){
    // Simulator and firmware both call once after their watch screen and
    // pointer are ready. Ignore auxiliary input devices and displays.
    navigate_action=navigate;
    auto* display=lv_obj_get_display(home);
    for(auto* input=lv_indev_get_next(nullptr);input;input=lv_indev_get_next(input)){
        if(lv_indev_get_type(input)!=LV_INDEV_TYPE_POINTER||lv_indev_get_display(input)!=display)continue;
        auto cb=lv_indev_get_read_cb(input);
        if(cb==read_pointer)return;
        if(!cb)continue;
        pointer=input;original_read=cb;
        watch_scroll_tune(pointer);
        down=false;pressed_screen=nullptr;gesture.reset();pending=EdgeAction::None;
        lv_indev_set_read_cb(pointer,read_pointer);
        return;
    }
}

bool edge_navigation_candidate(){return down && contact_screen==lv_screen_active() && gesture.candidate();}

void edge_navigation_cancel(){
    if(down&&gesture.bottom_candidate()&&pointer)lv_indev_wait_release(pointer);
    pending=EdgeAction::None;stack_pending=false;stack_candidate=false;stack_swipe=false;
    gesture.reset();contact_screen=nullptr;
}

void edge_navigation_tick(){
    if(stack_pending){
        stack_pending=false;
        if(allowed()&&lv_screen_active()==pending_screen)layout_stack_swipe(stack_left);
    }
    if(pending==EdgeAction::None)return;
    const uint32_t now=lv_tick_get();
    // Act after input processing, only if the same screen still owns the
    // first dispatch. Cooperative add-on exits and modal cleanup may take
    // another UI tick. Retry briefly, never bypass shutdown or the PIN gate.
    if(!navigate_action||!allowed()||now-pending_at>=3000||
       (!dispatched&&lv_screen_active()!=pending_screen)){
        edge_navigation_cancel();return;
    }
    if(int32_t(now-retry_at)<0)return;
    dispatched=true;
    retry_at=now+120;
    if(navigate_action(pending))pending=EdgeAction::None;
}
