#include "tool_policy.h"
#include "../../radio_manager.h"
#include "../../mouse_hid.h"
#include "../../webpanel.h"
#include "../../panel_session.h"
#include <Arduino.h>
#include "../../panel_data.h"
#include "../../pin_lock_screen.h"
#include "../../power_manager.h"
#include "../../wifi_manager.h"
#include <WiFi.h>
namespace { bool mouse=false,web=false;PanelMode panel_mode=PanelMode::AccessPoint;PanelAccess panel_access=PanelAccess::Manage;PanelSessionClock panel_timer;bool pause_handled=false;const char* panel_status="Stopped"; }
bool mouse_hid_start(){
    if(!tool_policy_enabled("Mouse")||!radio_mode_allows(RadioKind::Bluetooth))return false;mouse=true;return true;}
void mouse_hid_stop(){mouse=false;}
void mouse_hid_tick(){}
bool mouse_hid_is_starting(){return false;}
bool mouse_hid_is_stopping(){return false;}
bool mouse_hid_is_running(){return mouse;}
bool mouse_hid_is_connected(){return mouse;}
void mouse_hid_move(int,int){}
void mouse_hid_click(uint8_t){}
void mouse_hid_scroll(int){}
bool webpanel_start_mode(PanelMode mode,PanelAccess access,uint32_t max_minutes,uint32_t idle_minutes){
    if((max_minutes!=30&&max_minutes!=60)||(idle_minutes!=5&&idle_minutes!=15))return false;
    if(web||pin_lock_active()||!pin_settings_configured()||!tool_policy_enabled("Panel")||!radio_mode_allows(RadioKind::Wifi)){panel_status="Unlock / configure PIN and allow WiFi";return false;}
    if(mode==PanelMode::Lan&&!wifi_manager_connected()){panel_status="Connect WiFi first";return false;}
    if(mode==PanelMode::AccessPoint&&(wifi_manager_connected()||!radio_session_begin(RadioSession::Panel))){panel_status="WiFi busy";return false;}
    if(mode==PanelMode::AccessPoint)WiFi.mode(WIFI_MODE_AP);panel_access=access;pause_handled=false;panel_timer.start(millis(),max_minutes,idle_minutes);panel_mode=mode;web=true;panel_status="Ready";return true;
}
void webpanel_stop(){panel_data_close();panel_api_close();if(web&&panel_mode==PanelMode::AccessPoint){WiFi.mode(WIFI_OFF);radio_session_end(RadioSession::Panel);if(radio_mode(RadioKind::Wifi)==RadioMode::On)wifi_manager_set_powered(true);}web=false;panel_status="Stopped";}
bool webpanel_is_running(){return web;}
void webpanel_tick(){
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
const char* webpanel_address(){return "https://192.168.4.1";}
const char* webpanel_password(){return "SIMULATED-PASSWORD";}
const char* webpanel_token(){return "012345";}
const char* webpanel_fingerprint(){return "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";}
const char* webpanel_status(){return panel_status;}
