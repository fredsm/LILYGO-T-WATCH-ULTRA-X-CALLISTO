#include "tool_policy.h"
#include "../../radio_manager.h"
#include "../../mouse_hid.h"
#include "../../webpanel.h"
namespace { bool mouse=false,web=false; }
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
void webpanel_start(){
    if(!tool_policy_enabled("Panel"))return;web=true;}
void webpanel_stop(){web=false;}
bool webpanel_is_running(){return web;}
void webpanel_tick(){}
const char* webpanel_ssid(){return "TWatch-SIM";}
