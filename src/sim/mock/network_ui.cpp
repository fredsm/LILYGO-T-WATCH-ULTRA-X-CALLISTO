#include "../../radio_manager.h"
#include "../../subghz_manager.h"
#include "../../pager.h"
#include "WiFi.h"
#include "esp_bt.h"
#include "../../gps_manager.h"
#include "../../meshtastic.h"
#include "tool_policy.h"
#include "../../esp_now_link.h"
#include "../../calmati_remote.h"
#include "../../meshtastic.h"
#include <cstring>
namespace {bool active=false,mesh=false,connected=false; EnowPeer peer={{2,0,0,0,0,1},123,"SIM peer",0,false};}
bool meshtastic_prepare(){return true;}
void meshtastic_set_active(bool v){if(v&&(!radio_mode_allows(RadioKind::LoRa)||!tool_policy_enabled("Meshtastic")))return;if(v&&(subghz_active()||pager_is_running()||!sx1262_power_acquire()))return;mesh=v;if(!v)sx1262_power_release_if_idle();if(v&&meshtastic_position_sharing_enabled()){if(!gps_manager_acquire(GpsClient::Mesh))meshtastic_set_position_sharing(false,0);}else gps_manager_release(GpsClient::Mesh); }
float meshtastic_get_rssi(){return -70;}
bool meshtastic_get_cad(){return false;}
int meshtastic_get_rx_count(){return 0;}
bool esp_now_link_set_active(bool v){
    if(v==active)return true;
    if(v){
        if(!tool_policy_enabled("ESP-NOW")||WiFi.getMode()!=WIFI_OFF||sim_ble_active||
           !radio_session_begin(RadioSession::ESPNow))return false;
        WiFi.mode(WIFI_STA);
    }else{WiFi.mode(WIFI_OFF);radio_session_end(RadioSession::ESPNow);}
    active=v;return true;}
bool esp_now_link_is_active(){return active;}
uint32_t esp_now_link_self_id(){return 1;}
const char* esp_now_link_self_name(){return "SIM watch";}
uint8_t esp_now_link_channel(){return 6;}
int esp_now_link_peer_count(){return active?1:0;}
const EnowPeer* esp_now_link_peer(int i){return active&&i==0?&peer:nullptr;}
const EnowPeer* esp_now_link_peer_by_id(uint32_t id){return active&&id==peer.id?&peer:nullptr;}
const EnowMessage* esp_now_link_msg(int){return nullptr;}
void esp_now_link_mark_read(){}
bool esp_now_link_send_text_to(const char*,uint32_t){return false;}
bool calmati_connect(uint32_t){if(!tool_policy_enabled("tool:api/dongle"))return false;connected=true;return true;}
bool calmati_is_connected(){return connected;}
bool calmati_send(const char*,String& out){out="Disabled in simulator";return false;}
bool calmati_status(String& out){out="{}";return true;}
bool calmati_aps(String& out){out="[]";return true;}
bool calmati_get(const char*,String& out){out="[]";return true;}
const char* calmati_ap_ssid(){return "SIM-CALMATI";}

bool meshtastic_is_active(){return mesh;}
