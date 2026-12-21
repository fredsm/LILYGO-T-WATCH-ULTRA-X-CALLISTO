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
bool phone_link_connected(){return false;}
void clock_screen_set_dim_timeout(uint32_t){}
void clock_screen_set_dim_brightness(uint8_t){}
