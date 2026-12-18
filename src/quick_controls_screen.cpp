#include "screen_owner.h"
#include "subghz_manager.h"
#include "quick_controls_screen.h"
#include "layout_config.h"
#include "pin_lock_screen.h"
#include "battery_footer.h"
#include "power_manager.h"
#include <LilyGoLib.h>
#include <esp_bt.h>
#include <esp_wifi.h>
#include <WiFi.h>
#include "radio_control.h"
#include "pager.h"
#include "band_scanner_screen.h"
void clock_screen_show();
void main_loop_request_lvgl_priority(int);
#include "tools_screen.h"
#include "time_screen.h"
#include "gps_screen.h"
#include "lora_screen.h"
#include "wifi_manager.h"
#include "bluetooth_manager.h"
#include "nfc_screen.h"
#include "settings_screen.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
namespace {
constexpr int tile_width=160, tile_height=88, tile_row_pitch=100;
constexpr int tile_left=35, tile_column_pitch=180, tile_top=76;
constexpr int action_top=380, action_height=60;
lv_obj_t* quick=nullptr;
lv_obj_t* clip=nullptr;
lv_timer_t* close_timer=nullptr;
uint32_t close_started=0;
constexpr uint32_t close_duration_ms=100, close_interval_ms=16;
lv_obj_t* quick_root=nullptr;
lv_obj_t* covered=nullptr;
bool (*exit_to_home)()=nullptr;
lv_obj_t* panel_container(){return clip?clip:quick;}
void cancel_close(){
    if(close_timer){lv_timer_delete(close_timer);close_timer=nullptr;}
    close_started=0;
}
void restore_clip(){if(clip)lv_obj_set_height(clip,LV_PCT(100));}
void close_tick(lv_timer_t*){
    const uint32_t elapsed=lv_tick_elaps(close_started);
    if(!covered||lv_screen_active()!=covered||power_screen_off()||power_screen_locked()||
       power_is_asleep()||power_shutting_down()||pin_lock_active()||elapsed>=close_duration_ms){
        quick_controls_dismiss();return;
    }
    // The content keeps its original full-screen geometry. Only its parent's
    // bottom clipping edge moves; the already-loaded screen underneath is fixed.
    auto* display=lv_obj_get_display(clip);
    const int height=lv_display_get_vertical_resolution(display);
    const int remaining=height*(close_duration_ms-elapsed)/close_duration_ms;
    lv_obj_update_layout(clip);
    const int previous=lv_obj_get_height(clip);
    if(remaining>=previous)return;
    // Resizing a stationary clip normally invalidates its old full area.
    // Only its newly uncovered strip changes pixels. Complete the layout
    // synchronously with invalidation suppressed, then redraw that strip.
    const bool enabled=lv_display_is_invalidation_enabled(display);
    if(enabled)lv_display_enable_invalidation(display,false);
    lv_obj_set_height(clip,remaining);
    lv_obj_update_layout(clip);
    if(enabled){
        lv_display_enable_invalidation(display,true);
        const lv_area_t strip={0,remaining,lv_display_get_horizontal_resolution(display)-1,previous-1};
        lv_obj_invalidate_area(covered,&strip);
    }
    main_loop_request_lvgl_priority(8);
}
void covered_unloading(lv_event_t*){
    quick_controls_dismiss();
}
lv_obj_t* notice=nullptr;
BatteryFooter battery;
lv_obj_t* wifi_network=nullptr;
void refresh_wifi_network(bool on){
    char text[33]={};
    if(on && !radio_control_driver_busy()){
        if(WiFi.getMode()==WIFI_MODE_AP)std::strcpy(text,"Access point");
        else if(wifi_manager_connected()){
            const auto ssid=WiFi.SSID();
            std::snprintf(text,sizeof(text),"%s",ssid.length()?ssid.c_str():"Connected");
            for(char* p=text;*p;++p)if(static_cast<unsigned char>(*p)<32)*p=' ';
        }else std::strcpy(text,"Not connected");
    }
    // LVGL's dot mode can shorten its internal copy. Compare the full SSID.
    static char previous[33]={};
    if(std::strcmp(previous,text)){
        std::strcpy(previous,text);
        lv_label_set_text(wifi_network,text);
    }
}
lv_obj_t* brightness_value=nullptr;
RadioKind notice_kind=RadioKind::Count;
lv_obj_t* brightness_tile=nullptr;
lv_obj_t* action_tiles[LAYOUT_ACTION_COUNT]={};
void tile_icons_passthrough(lv_obj_t* obj){
    for(unsigned i=0;i<lv_obj_get_child_count(obj);++i){
        auto* child=lv_obj_get_child(obj,i);lv_obj_clear_flag(child,LV_OBJ_FLAG_CLICKABLE);
        tile_icons_passthrough(child);
    }
}
struct Control {
    const char* name;const char* icon;RadioKind kind;
    lv_obj_t* tile=nullptr;lv_obj_t* value=nullptr;lv_obj_t* mode=nullptr;
    Control(const char* n,const char* i,RadioKind k):name(n),icon(i),kind(k){}
};
Control controls[]={
    {"Wi-Fi",LV_SYMBOL_WIFI,RadioKind::Wifi},
    {"Bluetooth",LV_SYMBOL_BLUETOOTH,RadioKind::Bluetooth},
    {"GPS",LV_SYMBOL_GPS,RadioKind::Gps},
    {"LoRa",LV_SYMBOL_CALL,RadioKind::LoRa},
    {"NFC",LV_SYMBOL_CHARGE,RadioKind::Nfc},
};
void toggle(lv_event_t* e){
    auto* c=static_cast<Control*>(lv_event_get_user_data(e));
    notice_kind=c->kind;
    if(radio_control_pending(c->kind))lv_label_set_text(notice,"Radio change in progress");
    else if(!radio_control_set_mode(c->kind,radio_control_next(radio_mode(c->kind)))){notice_kind=RadioKind::Count;lv_label_set_text(notice,"Could not change radio mode");}
    else lv_label_set_text(notice,radio_control_status(c->kind));
    quick_controls_screen_refresh();
}
lv_obj_t* make_control(int index,const char* name,const char* icon,lv_obj_t** value,bool wifi=false){
    auto* tile=lv_button_create(quick);
    lv_obj_set_pos(tile,tile_left+(index%2)*tile_column_pitch,tile_top+(index/2)*tile_row_pitch);
    lv_obj_set_size(tile,tile_width,tile_height);
    lv_obj_set_style_radius(tile,18,0);lv_obj_set_style_pad_all(tile,6,0);
    lv_obj_set_style_bg_color(tile,lv_color_hex(0x172331),0);
    lv_obj_set_style_border_width(tile,1,0);lv_obj_set_style_border_color(tile,lv_color_hex(0x344657),0);
    auto* glyph=lv_label_create(tile);lv_label_set_text(glyph,icon);
    // Keep the mode and radio status row clear of the icon.
    lv_obj_set_style_text_font(glyph,wifi?&lv_font_montserrat_20:&lv_font_montserrat_28,0);
    lv_obj_align(glyph,LV_ALIGN_CENTER,0,wifi?-11:-9);
    auto* label=lv_label_create(tile);lv_label_set_text(label,name);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_16,0);lv_obj_align(label,LV_ALIGN_BOTTOM_MID,0,wifi?-14:-3);
    if(wifi){
        wifi_network=lv_label_create(tile);
        lv_obj_set_style_text_font(wifi_network,&lv_font_montserrat_10,0);
        lv_obj_set_style_text_color(wifi_network,lv_color_hex(0xd1f6ef),0);
        lv_obj_set_style_text_align(wifi_network,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_set_size(wifi_network,140,lv_font_montserrat_10.line_height);
        lv_label_set_long_mode(wifi_network,LV_LABEL_LONG_DOT);
        lv_label_set_text(wifi_network,"");
        lv_obj_align(wifi_network,LV_ALIGN_BOTTOM_MID,0,0);
    }
    *value=lv_label_create(tile);
    lv_obj_set_style_text_font(*value,&lv_font_montserrat_14,0);
    lv_obj_align(*value,LV_ALIGN_TOP_RIGHT,-2,-1);
    tile_icons_passthrough(tile);return tile;
}

}
void quick_controls_screen_create(){
    if(quick)return;
    quick_root=owned_screen_create("Quick Controls","quick controls");
    lv_obj_clear_flag(quick_root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(quick_root,0,0);
    lv_obj_set_style_border_width(quick_root,0,0);
    // Fixed content inside a transparent clip, used only for swipe dismissal.
    // If the extra object cannot be allocated, retain immediate dismissal.
    clip=lv_obj_create(quick_root);
    if(clip){
        lv_obj_remove_style_all(clip);
        lv_obj_set_size(clip,LV_PCT(100),LV_PCT(100));
        lv_obj_clear_flag(clip,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_OVERFLOW_VISIBLE));
        lv_obj_set_pos(clip,0,0);
    }
    quick=lv_obj_create(clip?clip:quick_root);
    lv_obj_set_size(quick,LV_PCT(100),lv_display_get_vertical_resolution(lv_obj_get_display(quick_root)));
    lv_obj_add_flag(quick,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(quick,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(quick,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(quick,0,0);
    lv_obj_set_style_bg_opa(quick,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(quick,lv_color_hex(0x080e17),0);lv_obj_set_style_pad_all(quick,0,0);
    lv_obj_set_style_border_width(quick,0,0);lv_obj_set_style_text_color(quick,lv_color_white(),0);
    auto* title=lv_label_create(quick);lv_label_set_text(title,"QUICK CONTROLS");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,32);
    for(int i=0;i<5;++i){auto& c=controls[i];c.tile=make_control(i,c.name,c.icon,&c.value,c.kind==RadioKind::Wifi);
        c.mode=lv_label_create(c.tile);lv_obj_set_style_text_font(c.mode,&lv_font_montserrat_10,0);
        lv_obj_align(c.mode,LV_ALIGN_TOP_LEFT,2,-1);lv_obj_clear_flag(c.mode,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c.tile,toggle,LV_EVENT_CLICKED,&c);
    }
    auto* brightness=brightness_tile=make_control(5,"Brightness",LV_SYMBOL_EYE_OPEN,&brightness_value);
    lv_obj_add_event_cb(brightness,[](lv_event_t*){
        int value=settings_get_brightness();
        settings_set_brightness(value<DEVICE_MAX_BRIGHTNESS_LEVEL*2/5 ? DEVICE_MAX_BRIGHTNESS_LEVEL*2/3 :
            value<DEVICE_MAX_BRIGHTNESS_LEVEL*4/5 ? DEVICE_MAX_BRIGHTNESS_LEVEL : DEVICE_MAX_BRIGHTNESS_LEVEL/3);
        quick_controls_screen_refresh();
    },LV_EVENT_CLICKED,nullptr);
    auto* settings=action_tiles[0]=lv_button_create(quick);lv_obj_set_size(settings,tile_width,action_height);
    lv_obj_set_pos(settings,tile_left,action_top);lv_obj_set_style_radius(settings,14,0);
    lv_obj_set_style_bg_color(settings,lv_color_hex(0x26394c),0);
    auto* settings_label=lv_label_create(settings);
    lv_label_set_text(settings_label,LV_SYMBOL_SETTINGS "  Settings");lv_obj_center(settings_label);
    tile_icons_passthrough(settings);
    lv_obj_add_event_cb(settings,[](lv_event_t*){
        auto leave=exit_to_home;
        if(leave){
            quick_controls_dismiss();
            if(!leave())return;
        }
        settings_screen_launch();
    },LV_EVENT_CLICKED,nullptr);
    auto* lock=action_tiles[1]=lv_button_create(quick);lv_obj_set_size(lock,tile_width,action_height);
    lv_obj_set_pos(lock,tile_left+tile_column_pitch,action_top);lv_obj_set_style_radius(lock,14,0);
    lv_obj_set_style_bg_color(lock,lv_color_hex(0x26394c),0);
    auto* lock_icon=pin_lock_icon_create(lock,lv_color_white(),20);
    lv_obj_align(lock_icon,LV_ALIGN_LEFT_MID,24,0);
    auto* lock_label=lv_label_create(lock);
    lv_label_set_text(lock_label,"Lock");lv_obj_align(lock_label,LV_ALIGN_CENTER,10,0);
    tile_icons_passthrough(lock);
    lv_obj_add_event_cb(lock,[](lv_event_t*){
        if(covered){
            auto leave=exit_to_home;
            quick_controls_dismiss();
            if(leave)leave();
        }
        pin_lock_activate();
    },LV_EVENT_CLICKED,nullptr);
    notice=lv_label_create(quick);lv_label_set_text(notice,"Swipe up to close");
    lv_obj_set_width(notice,340);lv_obj_set_style_text_align(notice,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_font(notice,&lv_font_montserrat_14,0);
    lv_obj_align(notice,LV_ALIGN_BOTTOM_MID,0,-36);
    battery.build(quick);
    // Direction and dismissal are handled by the shared raw pointer capture.
    // No competing LVGL gesture handler can close the panel on a down-swipe.
    quick_controls_screen_apply_layout();
    quick_controls_screen_refresh();
    lv_timer_create([](lv_timer_t*){if(quick_controls_screen_is_active())quick_controls_screen_refresh();},250,nullptr);
}
void quick_controls_screen_apply_layout(){
    if(!quick)return;
    const auto& c=layout_config();
    lv_obj_t* tiles[LAYOUT_CONTROL_COUNT]={controls[0].tile,controls[1].tile,
        controls[2].tile,controls[3].tile,controls[4].tile,brightness_tile};
    for(auto* tile:tiles)lv_obj_add_flag(tile,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<c.control_count;++i){
        auto* tile=tiles[c.controls[i]];
        lv_obj_set_pos(tile,tile_left+(i%2)*tile_column_pitch,tile_top+(i/2)*tile_row_pitch);
        lv_obj_clear_flag(tile,LV_OBJ_FLAG_HIDDEN);
    }
    for(auto* tile:action_tiles)lv_obj_add_flag(tile,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<c.action_count;++i){
        auto* tile=action_tiles[c.actions[i]];
        lv_obj_set_pos(tile,tile_left+i*tile_column_pitch,action_top);
        lv_obj_clear_flag(tile,LV_OBJ_FLAG_HIDDEN);
    }
}
static void prepare_controls(){
    if(!quick)quick_controls_screen_create();
    notice_kind=RadioKind::Count;
    lv_label_set_text(notice,"Swipe up to close");
    main_loop_request_lvgl_priority(8);
    quick_controls_screen_refresh();
}
void quick_controls_screen_show(){
    if(covered)return;
    prepare_controls();
    lv_screen_load(quick_root);
}
// Keep the current screen loaded. Unloading a tool can release its radio,
// cancel jobs and discard the very view we want to return to.
void quick_controls_overlay_show(bool (*return_home)()){
    if(quick_controls_screen_is_active())return;
    prepare_controls();
    covered=lv_screen_active();
    exit_to_home=return_home;
    lv_obj_add_event_cb(covered,covered_unloading,LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_set_parent(panel_container(),lv_display_get_layer_top(lv_obj_get_display(covered)));
    lv_obj_set_pos(panel_container(),0,0);
}
bool quick_controls_screen_is_active(){
    return covered || (quick_root && lv_screen_active()==quick_root);
}
bool quick_controls_closing(){return close_timer!=nullptr;}
void quick_controls_dismiss_swipe(){
    if(!quick_controls_screen_is_active()||close_timer)return;
    if(!clip){quick_controls_dismiss();return;}
    close_timer=lv_timer_create(close_tick,close_interval_ms,nullptr);
    if(!close_timer){quick_controls_dismiss();return;}
    if(!covered){
        // The Home entry uses a standalone screen. Reveal the actual watch
        // face under the existing panel without constructing a second view.
        lv_obj_set_parent(clip,lv_display_get_layer_top(lv_obj_get_display(quick_root)));
        lv_obj_set_pos(clip,0,0);
        clock_screen_show();
        covered=lv_screen_active();
        lv_obj_add_event_cb(covered,covered_unloading,LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    }
    close_started=lv_tick_get();
    lv_timer_reset(close_timer);
    main_loop_request_lvgl_priority(8);
}
bool quick_controls_dismiss(){
    cancel_close();
    if(covered){
        lv_obj_remove_event_cb_with_user_data(covered,covered_unloading,nullptr);
        covered=nullptr;
        exit_to_home=nullptr;
        lv_obj_set_parent(panel_container(),quick_root);
        lv_obj_set_pos(panel_container(),0,0);
        restore_clip();
        return true;
    }
    if(!quick_controls_screen_is_active())return false;
    clock_screen_show();
    return true;
}
void quick_controls_screen_refresh(){
    if(!quick||close_timer)return;
    battery.refresh();
    for(auto& c:controls){bool on=radio_control_powered(c.kind);
        if(c.kind==RadioKind::Wifi)refresh_wifi_network(on);
        const auto mode=radio_mode(c.kind);
        const char* text=mode==RadioMode::On?"Mode: On":mode==RadioMode::Off?"Mode: Off":"Mode: Auto";
        if(std::strcmp(lv_label_get_text(c.mode),text))lv_label_set_text(c.mode,text);
        const char* state=on?"ON":"OFF";
        if(std::strcmp(lv_label_get_text(c.value),state)){
            lv_label_set_text(c.value,state);
            lv_obj_set_style_bg_color(c.tile,lv_color_hex(on?0x125348:0x172331),0);
            lv_obj_set_style_border_color(c.tile,lv_color_hex(on?0x3ce0b2:0x344657),0);
        }
    }
    if(notice_kind!=RadioKind::Count){
        const char* status=radio_control_status(notice_kind);
        if(strcmp(lv_label_get_text(notice),status))lv_label_set_text(notice,status);
    }
    char brightness[12];snprintf(brightness,sizeof(brightness),"%d%%",settings_get_brightness()*100/DEVICE_MAX_BRIGHTNESS_LEVEL);
    if(strcmp(lv_label_get_text(brightness_value),brightness))lv_label_set_text(brightness_value,brightness);
}
