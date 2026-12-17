#include "tool_policy.h"
#include "../../ble_pair_audit.h"
#include <vector>
#include <algorithm>
#include "../../pingsweep.h"
#include "../../hostresolve.h"
#include "../../wifi_creds.h"
#include "../../wifi_manager.h"
#include "../../bluetooth_manager.h"
#include "../../radio_manager.h"
#include "esp_bt.h"
#include "WiFi.h"
#include <cstring>
namespace {int devices=0;String sweep_ssid="";}
void tools_screen_show();
void pingsweep_start(){
    if(!tool_policy_enabled("tool:wifi-audit/networks")&&!tool_policy_enabled("tool:wifi-audit/cameras"))return;devices=1;sweep_ssid=WiFi.SSID();}
void pingsweep_stop(){}
bool pingsweep_is_running(){return false;}
int pingsweep_scanned(){return devices;}
int pingsweep_total(){return 1;}
int pingsweep_device_count(){return devices;}
bool pingsweep_results_match_current_network(){return devices&&WiFi.status()==WL_CONNECTED&&WiFi.SSID()==sweep_ssid;}
const PingDevice* pingsweep_device(int i){static PingDevice d={0xc000020a,2,{},false,"SIM host",PNAME_PTR};return i==0&&devices?&d:nullptr;}
bool hostresolve_is_running(){return false;}
void hostresolve_get_stats(HostResolveStats* p){*p={};}
namespace { std::vector<ble_scan_cb_t> ble_consumers; int ble_holds=0; bool exclusive_owned=false,manual_power=false; }
bool ble_scan_add(ble_scan_cb_t cb){
 if(exclusive_owned||!radio_mode_allows(RadioKind::Bluetooth))return false;
 if(std::find(ble_consumers.begin(),ble_consumers.end(),cb)==ble_consumers.end())ble_consumers.push_back(cb);
 sim_ble_active=true;
 esp_ble_gap_cb_param_t p{};
 // Synthetic Remote ID advert consumed by the original drone decoder.
 p.scan_rst.adv_data_len=30;p.scan_rst.ble_adv[0]=29;p.scan_rst.ble_adv[1]=0x16;
 p.scan_rst.ble_adv[2]=0xfa;p.scan_rst.ble_adv[3]=0xff;p.scan_rst.ble_adv[4]=0x0d;
 p.scan_rst.ble_adv[5]=2;p.scan_rst.ble_adv[6]=0x21;
 std::memcpy(p.scan_rst.ble_adv+7,"SIM-DRONE-0001",14);cb(&p);return true;
}
void ble_scan_remove(ble_scan_cb_t cb){ble_consumers.erase(std::remove(ble_consumers.begin(),ble_consumers.end(),cb),ble_consumers.end());sim_ble_active=manual_power||ble_holds||!ble_consumers.empty()||exclusive_owned;}
bool ble_scan_active(){return !ble_consumers.empty();}
int ble_scan_consumer_count(){return int(ble_consumers.size());}
bool phone_link_connected(){return false;}
void clock_screen_set_dim_timeout(uint32_t){}
void clock_screen_set_dim_brightness(uint8_t){}

static uint32_t stack_epoch=0;
uint32_t ble_stack_epoch(){return stack_epoch;}
int ble_stack_user_count(){return ble_holds;}
bool ble_stack_acquire(){if(exclusive_owned||!radio_mode_allows(RadioKind::Bluetooth))return false;++ble_holds;sim_ble_active=true;return true;}
void ble_stack_release(){if(ble_holds && --ble_holds==0)++stack_epoch;sim_ble_active=manual_power||ble_holds||!ble_consumers.empty()||exclusive_owned;}
static ble_gap_forward_t forward=nullptr;
void ble_gap_forward_set(ble_gap_forward_t cb){forward=cb;}
bool bluetooth_manager_unclaimed(){
    return sim_ble_active && !exclusive_owned && !manual_power && !ble_holds && ble_consumers.empty() && !forward;
}
bool bluetooth_manager_release_unclaimed(){
    RadioTransition lock;
    if(!lock || radio_mode(RadioKind::Bluetooth)!=RadioMode::Auto ||
       radio_job_busy() || radio_session_active()!=RadioSession::None ||
       radio_manager_stats().suspended || WiFi.getMode()!=WIFI_OFF ||
       !bluetooth_manager_unclaimed())return false;
    sim_ble_active=false;
    return true;
}


bool ble_exclusive_acquire(){
    if(WiFi.getMode()!=WIFI_OFF || !radio_mode_allows(RadioKind::Bluetooth))return false;
    if(manual_power && radio_mode(RadioKind::Bluetooth)==RadioMode::On && !ble_holds && ble_consumers.empty())
        bluetooth_manager_set_powered(false);
    if(exclusive_owned || manual_power || ble_holds || !ble_consumers.empty() || bpa_is_running())return false;
    exclusive_owned=true;sim_ble_active=true;return true;
}
bool ble_exclusive_release(){
    exclusive_owned=false;sim_ble_active=manual_power||ble_holds||!ble_consumers.empty();
    return true;
}
namespace { bool advertiser_owned=false; }
bool ble_advertiser_acquire(){
    if(!ble_exclusive_acquire())return false;
    advertiser_owned=true;return true;
}
void ble_advertiser_release(){if(advertiser_owned){advertiser_owned=false;ble_exclusive_release();}}
bool ble_advertiser_active(){return advertiser_owned;}

bool bluetooth_manager_exclusive_active(){return exclusive_owned;}
void bluetooth_manager_drain(){if(radio_mode(RadioKind::Bluetooth)==RadioMode::Off&&!exclusive_owned){manual_power=false;++stack_epoch;ble_holds=0;ble_consumers.clear();sim_ble_active=false;}}
bool bluetooth_manager_manual_powered(){return manual_power;}
bool bluetooth_manager_powered(){return sim_ble_active;}
bool bluetooth_manager_set_powered(bool on){
    if(on&&(exclusive_owned||!radio_mode_allows(RadioKind::Bluetooth)||WiFi.getMode()!=WIFI_OFF))return false;
    manual_power=on;
    sim_ble_active=manual_power||ble_holds||!ble_consumers.empty()||exclusive_owned;
    return on?manual_power:!sim_ble_active;
}

bool bluetooth_manager_release_manual(){bluetooth_manager_set_powered(false);return !manual_power;}
