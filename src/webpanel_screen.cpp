#include "screen_owner.h"
#include "webpanel_screen.h"
#include "webpanel.h"
#include "encryption_manager.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "wifi_manager.h"
#include "radio_control.h"
#include "bluetooth_manager.h"
#include "ble_smart_link_manager.h"
#include <lvgl.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
static lv_obj_t *screen=nullptr,*info=nullptr,*ap=nullptr,*lan=nullptr,*stop=nullptr,*permission=nullptr,*duration=nullptr,*idle=nullptr,*pin_setup=nullptr;
static lv_obj_t *resume_btn=nullptr,*extend_btn=nullptr;
static lv_timer_t *timer=nullptr,*start_timer=nullptr;
static PanelMode chosen=PanelMode::AccessPoint;
static bool pending=false,starting=false,full_fingerprint=false;
static const char* notice=nullptr;
static PanelAccess chosen_access=PanelAccess::Manage;
static unsigned chosen_duration=30,chosen_idle=5;
static lv_obj_t *qr=nullptr,*qr_action=nullptr;
static void close_qr(){
    webpanel_pair_revoke();
    if(!qr)return;
    auto* buf=lv_canvas_get_draw_buf(qr);
    if(buf&&buf->data)encryption::clear(buf->data,buf->data_size);
    lv_obj_delete(qr);qr=nullptr;
}
static void display_qr(){
#if LV_USE_QRCODE
    if(!webpanel_screen_is_active())return;
    close_qr();
    PanelPairUrl url{};
    bool ok=webpanel_pair_issue(url);
    if(ok){
        qr=lv_qrcode_create(screen);
        if(qr){
            lv_qrcode_set_size(qr,240);
            lv_qrcode_set_quiet_zone(qr,true);
            lv_qrcode_set_dark_color(qr,lv_color_black());
            lv_qrcode_set_light_color(qr,lv_color_white());
            lv_obj_clear_flag(qr,LV_OBJ_FLAG_CLICKABLE);
            lv_obj_move_to_index(qr,1);
        }
        auto* buf=qr?lv_canvas_get_draw_buf(qr):nullptr;
        ok=buf&&buf->header.w==240&&lv_qrcode_update(qr,url,strlen(url))==LV_RESULT_OK;
    }
    encryption::clear(url,sizeof(url));
    if(!ok)close_qr();
    lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
#endif
}
static void refresh(){
    if(!screen)return;
    bool running=webpanel_is_running();
    if(pin_settings_configured()||running)lv_obj_add_flag(pin_setup,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(pin_setup,LV_OBJ_FLAG_HIDDEN);
    for(auto* b:{ap,lan,permission,duration,idle}){if(running||pending||starting)lv_obj_add_state(b,LV_STATE_DISABLED);else lv_obj_remove_state(b,LV_STATE_DISABLED);}
    const bool paused=webpanel_is_paused();
    const uint32_t left=qr?webpanel_pair_remaining_ms():0;
    if(qr&&!left)close_qr();
    if(LV_USE_QRCODE&&running&&!paused){
        lv_obj_clear_flag(qr_action,LV_OBJ_FLAG_HIDDEN);
        auto* label=lv_obj_get_child(qr_action,0);
        const char* text=qr?"Manual login":"Show login QR";
        if(strcmp(lv_label_get_text(label),text))lv_label_set_text(label,text);
    }else lv_obj_add_flag(qr_action,LV_OBJ_FLAG_HIDDEN);
    if(paused)lv_obj_clear_flag(resume_btn,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(resume_btn,LV_OBJ_FLAG_HIDDEN);
    if(running)lv_obj_clear_flag(extend_btn,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(extend_btn,LV_OBJ_FLAG_HIDDEN);
    if(running){lv_obj_remove_state(stop,LV_STATE_DISABLED);
        if(paused){
            lv_label_set_text_fmt(info,"Paused due to inactivity\n%s   %u min remaining",webpanel_mode()==PanelMode::AccessPoint?"Direct AP":"LAN",unsigned((webpanel_session_remaining_ms()+59999)/60000));
            return;
        }
        const char* fp=webpanel_fingerprint();
        const size_t len=std::strlen(fp);
        const char* suffix=fp+(len>10?len-10:0);
        char fingerprint[112];
        if(full_fingerprint&&len==64)
            snprintf(fingerprint,sizeof(fingerprint),"SHA256 certificate:\n%.16s\n%.16s\n%.16s\n%.16s\nTap to shorten",fp,fp+16,fp+32,fp+48);
        else snprintf(fingerprint,sizeof(fingerprint),"SHA256: ...%s (tap for full)",suffix);
        lv_obj_add_flag(info,LV_OBJ_FLAG_CLICKABLE);
        if(qr&&!full_fingerprint){
            const char* mode=webpanel_mode()==PanelMode::AccessPoint?"AP":"LAN";
            char wifi[72]{};
            if(webpanel_mode()==PanelMode::AccessPoint)
                snprintf(wifi,sizeof(wifi),"Join %s  /  %s\n",webpanel_ssid(),webpanel_password());
            lv_label_set_text_fmt(info,"%sScan to sign in   %u s\n%s  %s\n%s   %u min remaining\n%s",
                wifi,unsigned((left+999)/1000),mode,webpanel_address(),
                webpanel_access()==PanelAccess::ViewOnly?"View only":"Management",
                unsigned((webpanel_session_remaining_ms()+59999)/60000),fingerprint);
            encryption::clear(wifi,sizeof(wifi));
        }else if(webpanel_mode()==PanelMode::AccessPoint)
            lv_label_set_text_fmt(info,"AP: %s\nPassword: %s\n%s\nPairing code: %s\n%s\n%s · %u min remaining",webpanel_ssid(),webpanel_password(),webpanel_address(),webpanel_token(),fingerprint,webpanel_access()==PanelAccess::ViewOnly?"View only":"Management",unsigned((webpanel_session_remaining_ms()+59999)/60000));
        else lv_label_set_text_fmt(info,"LAN: %s\nPairing code: %s\n%s\n%s · %u min remaining",webpanel_address(),webpanel_token(),fingerprint,webpanel_access()==PanelAccess::ViewOnly?"View only":"Management",unsigned((webpanel_session_remaining_ms()+59999)/60000));
    }else{
        full_fingerprint=false;lv_obj_clear_flag(info,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_state(stop,LV_STATE_DISABLED);
        const char* detail=notice?notice:!pin_settings_configured()?"Set a watch PIN before starting.":webpanel_status();
        lv_label_set_text_fmt(info,"%s\n\nAP: direct private WiFi\nLAN: connect to WiFi first\nHTTPS · watch PIN required\nVault credential: panel-auth-login\nCredential record + Panel grant",detail);
    }
}
static void verified(bool ok){
    pending=false;
    if(!tool_policy_enabled("Panel")||pin_lock_active()||power_screen_off()||power_shutting_down())return;
    notice=ok?"Starting secure Panel...":"Authorization cancelled.";
    starting=ok;webpanel_screen_show();
    if(!ok)return;
    // Let the watch draw the startup status before WiFi/TLS initialization.
    // This is still UI-owned; no concurrent Panel lifecycle or LVGL work.
    start_timer=lv_timer_create([](lv_timer_t*){
        start_timer=nullptr;starting=false;notice=nullptr;
        if(!webpanel_screen_is_active()||pin_lock_active()||power_screen_off()||power_shutting_down())return;
        if(radio_control_driver_busy()||radio_control_pending(RadioKind::Wifi))notice="Radio switching. Try again shortly.";
        else if(webpanel_start_mode(chosen,chosen_access,chosen_duration,chosen_idle))display_qr();
        refresh();
    },150,nullptr);
    if(start_timer)lv_timer_set_repeat_count(start_timer,1);
    else{starting=false;notice="Not enough memory to schedule Panel startup.";refresh();}
}

static void start(lv_event_t* e){
    if(webpanel_is_running()||pending||starting)return;
    chosen=lv_event_get_user_data(e)?PanelMode::Lan:PanelMode::AccessPoint;
    // Do not silently reject a tap. Keep a local explanation independent of
    // the backend status, and preserve the mandatory configured PIN.
    if(!pin_settings_configured())notice="Set a watch PIN below, then start Panel.";
    else if(!radio_mode_allows(RadioKind::Wifi))notice="WiFi is OFF. Select Auto or ON in WiFi.";
    else if(radio_control_pending(RadioKind::Wifi)||radio_control_driver_busy())notice="Radio switching. Try again shortly.";
    else if(bluetooth_manager_powered()&&!smart_link_manager_wifi_yieldable())notice="Bluetooth is active. Turn Bluetooth off first.";
    else if(chosen==PanelMode::Lan&&!wifi_manager_connected())notice="LAN: connect the watch to WiFi first.";
    else if(chosen==PanelMode::AccessPoint&&wifi_manager_connected())notice="Direct AP: disconnect WiFi first.";
    else{
        notice=nullptr;
        chosen_access=lv_dropdown_get_selected(permission)?PanelAccess::ViewOnly:PanelAccess::Manage;
        chosen_duration=lv_dropdown_get_selected(duration)?60:30;
        chosen_idle=lv_dropdown_get_selected(idle)?15:5;
        pending=true;
        if(pin_challenge_show("Authorize Panel",verified))return;
        pending=false;notice="Cannot show PIN authorization. Unlock the watch and retry.";
    }
    refresh();lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
}
static lv_obj_t* button(lv_obj_t* parent,const char* text,lv_event_cb_t cb,void* data=nullptr){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,320,46);auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);return b;}
void webpanel_screen_create(){
    if(screen)return;screen=owned_screen_create("Panel","webpanel");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_set_style_text_color(screen,lv_color_white(),0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(screen,26,0);lv_obj_set_style_pad_bottom(screen,40,0);lv_obj_set_style_pad_row(screen,8,0);lv_obj_set_scroll_dir(screen,LV_DIR_VER);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"WEB PANEL");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_set_style_text_color(title,lv_color_hex(0x20d6b7),0);
    info=lv_label_create(screen);lv_obj_set_width(info,340);lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_font(info,&lv_font_montserrat_14,0);lv_obj_set_style_text_align(info,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_add_event_cb(info,[](lv_event_t*){if(webpanel_is_running()){full_fingerprint=!full_fingerprint;refresh();}},LV_EVENT_CLICKED,nullptr);
    qr_action=button(screen,"Show login QR",[](lv_event_t*){
        if(qr){close_qr();full_fingerprint=false;refresh();return;}
        if(!webpanel_is_running()||webpanel_is_paused()||pending)return;
        pending=true;
        if(!pin_challenge_show("Authorize login QR",[](bool ok){
            pending=false;
            if(pin_lock_active()||power_screen_off()||power_shutting_down()||!tool_policy_enabled("Panel"))return;
            webpanel_screen_show();
            if(ok)display_qr();
            refresh();
        }))pending=false;
    });
    pin_setup=button(screen,"Set watch PIN",[](lv_event_t*){notice=nullptr;pin_settings_show_from(webpanel_screen_show);});
    resume_btn=button(screen,"Resume Panel",[](lv_event_t*){webpanel_resume();refresh();});
    extend_btn=button(screen,"Extend +30 min",[](lv_event_t*){webpanel_extend_session(true);refresh();});
    ap=button(screen,"Start direct AP",start);lan=button(screen,"Start LAN",start,reinterpret_cast<void*>(1));
    permission=lv_dropdown_create(screen);lv_dropdown_set_options(permission,"Management\nView only");lv_obj_set_width(permission,320);
    duration=lv_dropdown_create(screen);lv_dropdown_set_options(duration,"Session: 30 min\nSession: 60 min");lv_obj_set_width(duration,320);
    idle=lv_dropdown_create(screen);lv_dropdown_set_options(idle,"Idle: 5 min\nIdle: 15 min");lv_obj_set_width(idle,320);
    stop=button(screen,"Stop Panel",[](lv_event_t*){notice=nullptr;webpanel_stop();refresh();});
    lv_obj_add_event_cb(screen,[](lv_event_t* e){auto* old=static_cast<lv_obj_t*>(lv_event_get_target(e));close_qr();qr_action=nullptr;if(timer){lv_timer_delete(timer);timer=nullptr;}if(start_timer){lv_timer_delete(start_timer);start_timer=nullptr;notice="Startup cancelled.";}starting=false;full_fingerprint=false;screen=info=ap=lan=resume_btn=extend_btn=stop=permission=duration=idle=pin_setup=nullptr;lv_obj_delete_async(old);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    timer=lv_timer_create([](lv_timer_t*){refresh();},1000,nullptr);refresh();
}
void webpanel_screen_show(){if(!tool_policy_enabled("Panel"))return;if(pending&&!pin_challenge_is_active())pending=false;webpanel_screen_create();refresh();lv_screen_load(screen);}
bool webpanel_screen_is_active(){return screen&&lv_screen_active()==screen;}
