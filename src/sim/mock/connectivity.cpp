#include "tool_policy.h"
#include "../../radio_manager.h"
#include "../../mouse_hid.h"
#include "../../bluetooth_manager.h"
#include "hardware.hpp"
#include "../../webpanel.h"
#include "../../panel_session.h"
#include "../../panel_pairing.h"
#include <cstdio>
#include <random>
#include <Arduino.h>
#include "../../panel_data.h"
#include "../../pin_lock_screen.h"
#include "../../power_manager.h"
#include "../../wifi_manager.h"
#include <WiFi.h>
namespace { PanelPairing pairing;bool mouse=false,web=false;PanelMode panel_mode=PanelMode::AccessPoint;PanelAccess panel_access=PanelAccess::Manage;PanelSessionClock panel_timer;bool pause_handled=false;const char* panel_status="Stopped"; }
static bool mouse_slow=false;
bool mouse_hid_start(){
    if(!tool_policy_enabled("Mouse")||!radio_mode_allows(RadioKind::Bluetooth))return false;
    if(!mouse && !ble_exclusive_acquire())return false;
    mouse=true;return true;
}
void mouse_hid_stop(){
    if(mouse)ble_exclusive_release();
    mouse=false;mouse_slow=false;
}
void mouse_hid_tick(){}
bool mouse_hid_is_starting(){return false;}
bool mouse_hid_is_stopping(){return false;}
bool mouse_hid_is_running(){return mouse;}
bool mouse_hid_is_connected(){return mouse_hid_linked();}
bool mouse_hid_linked(){return mouse && sim::hardware.mouse_connected;}
static uint32_t slow_entries=0;
void mouse_hid_idle(bool idle){
    const bool next=mouse && idle && !mouse_hid_linked();
    if(next && !mouse_slow)++slow_entries;
    mouse_slow=next;
}
uint32_t mouse_hid_slow_entries(){return slow_entries;}
bool mouse_hid_slow_advertising(){return mouse_slow && !mouse_hid_linked();}
uint32_t mouse_hid_power_failures(){return 0;}
void mouse_hid_move(int,int){}
void mouse_hid_click(uint8_t){}
void mouse_hid_scroll(int){}
bool webpanel_start_mode(PanelMode mode,PanelAccess access,uint32_t max_minutes,uint32_t idle_minutes){
    if((max_minutes!=30&&max_minutes!=60)||(idle_minutes!=5&&idle_minutes!=15))return false;
    if(web||pin_lock_active()||!pin_settings_configured()||!tool_policy_enabled("Panel")||!radio_mode_allows(RadioKind::Wifi)){panel_status="Unlock / configure PIN and allow WiFi";return false;}
    if(mode==PanelMode::Lan&&!wifi_manager_connected()){panel_status="Connect WiFi first";return false;}
    if(mode==PanelMode::AccessPoint&&(wifi_manager_connected()||!radio_session_begin(RadioSession::Panel))){panel_status="WiFi busy";return false;}
    if(mode==PanelMode::AccessPoint)WiFi.mode(WIFI_MODE_AP);panel_access=access;pause_handled=false;panel_timer.start(millis(),max_minutes,idle_minutes);panel_mode=mode;web=true;power_panel_changed();panel_status="Ready";return true;
}
void webpanel_pair_revoke(){pairing.revoke();}
uint32_t webpanel_pair_remaining_ms(){
    if(!web||pin_lock_active()||power_screen_off()||!webpanel_session_remaining_ms()||webpanel_is_paused())pairing.revoke();
    return pairing.remaining(millis());
}
bool webpanel_pair_issue(PanelPairUrl& url){
    pairing.revoke();
    if(!web||pin_lock_active()||power_screen_off()||power_shutting_down()||!webpanel_session_remaining_ms()||webpanel_is_paused())return false;
    int n=std::snprintf(url,sizeof(url),"%s/#pair=",webpanel_address());
    if(n<=0||size_t(n)+64>=sizeof(url))return false;
    std::random_device rng;
    for(unsigned i=0;i<64;++i)url[n+i]="0123456789abcdef"[rng()&15];
    url[n+64]=0;pairing.issue(url+n,millis());return true;
}
void webpanel_stop(){webpanel_pair_revoke();panel_data_close();panel_api_close();if(web&&panel_mode==PanelMode::AccessPoint){WiFi.mode(WIFI_OFF);radio_session_end(RadioSession::Panel);if(radio_mode(RadioKind::Wifi)==RadioMode::On)wifi_manager_set_powered(true);}if(web){web=false;power_panel_changed();}panel_status="Stopped";}
bool webpanel_is_running(){return web;}
void webpanel_tick(){
    webpanel_pair_remaining_ms();
    panel_data_tick();panel_api_tick();
    if(web&&panel_data_busy())webpanel_record_activity();
    if(web&&!webpanel_session_remaining_ms())webpanel_stop();
    else if(webpanel_is_paused()&&!pause_handled){pause_handled=true;panel_status="Paused: idle";panel_api_pause();}
}
bool webpanel_record_activity(){return web&&panel_timer.activity(millis());}
bool webpanel_is_paused(){return web&&!webpanel_idle_remaining_ms();}
bool webpanel_resume(){
    if(!web||pin_lock_active()||power_screen_off()||power_shutting_down()||!panel_timer.resume(millis()))return false;
    pause_handled=false;panel_status="Ready";return true;
}
bool webpanel_extend_session(bool local){return web&&(!local||(!pin_lock_active()&&!power_screen_off()))&&panel_timer.extend(millis(),local);}
PanelMode webpanel_mode(){return panel_mode;}
PanelAccess webpanel_access(){return panel_access;}
uint32_t webpanel_session_remaining_ms(){return web?panel_timer.remaining(millis()):0;}
uint32_t webpanel_idle_remaining_ms(){return web?panel_timer.idle(millis()):0;}
const char* webpanel_ssid(){return "TWatch-SIM";}
const char* webpanel_address(){return !web?"":panel_mode==PanelMode::AccessPoint?"https://192.168.4.142":"https://192.0.2.10";}
const char* webpanel_password(){return "SIMULATED-PASSWORD";}
const char* webpanel_token(){return "012345";}
const char* webpanel_fingerprint(){return "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";}
const char* webpanel_status(){return panel_status;}
