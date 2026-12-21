#include "../../network_access.h"
#include "tool_policy.h"
// Host-only, deterministic fixtures. No real network, BLE, radio or phone I/O.
#include "../../portscan.h"
#include "../../ble_pair_audit.h"
#include "../../ble_signatures.h"
#include "../../bluetooth_manager.h"
#include "../../radio_manager.h"
#include "../../threat_radar.h"
#include "../../phone_link.h"
#include <lvgl.h>
#include <cstdio>
#include <cstring>
namespace {
 bool scanning=false,finished=false,pairing=false; int pair_count=0;
 uint32_t target=0,started=0; PortScanTech technique=PSTECH_TCP_CONNECT;
 PortScanPreset preset=PSPRE_TOP_20; uint16_t low=1,high=1024;
 int result_count=0; bool threats=true;
 PortScanResult results[]={{80,PSTATE_OPEN,0,"SIM HTTP service"},{443,PSTATE_OPEN,0,"SIM TLS service"}};
 void audit_report(const BleAdvertisement*){}
 void update_scan(){if(scanning && lv_tick_get()-started>=600){scanning=false;finished=true;result_count=2;}}
}
bool portscan_start(uint32_t ip,PortScanTech tech,PortScanPreset pre,uint16_t lo,uint16_t hi){
    if(!tool_policy_enabled("tool:wifi-audit/networks"))return false;
 if(scanning || !ip || !tech || (pre==PSPRE_CUSTOM && (!lo || lo>hi)))return false;
 if(!network_access_check_ip4("LAN Discovery",ip,"Port scan",0xc000020a,0xffffff00))return false;
 target=ip;technique=tech;preset=pre;low=lo;high=hi;started=lv_tick_get();scanning=true;finished=false;result_count=0;return true;
}
void portscan_stop(){scanning=false;}
bool portscan_is_running(){update_scan();return scanning;}
bool portscan_just_finished(){update_scan();bool v=finished;finished=false;return v;}
int portscan_scanned(){update_scan();return result_count;}
int portscan_total(){return 2;}
int portscan_result_count(){update_scan();return result_count;}
const PortScanResult* portscan_result(int i){return i>=0&&i<result_count?&results[i]:nullptr;}
void portscan_clear_results(){result_count=0;}
uint32_t portscan_target_ip(){return target;}
PortScanTech portscan_tech(){return technique;}
PortScanPreset portscan_preset(){return preset;}
uint16_t portscan_custom_lo(){return low;}
uint16_t portscan_custom_hi(){return high;}
void portscan_poll(){update_scan();}
bool bpa_start(){
    if(!tool_policy_enabled("tool:ble-audit/scanner")||!radio_mode_allows(RadioKind::Bluetooth))return false;
    if(pairing)return true;
    if(!ble_scan_add(audit_report))return false;
    pairing=true;pair_count=2;return true;
}
void bpa_stop(){pairing=false;ble_scan_remove(audit_report);ble_signatures_stop();}
bool bpa_is_running(){return pairing;}
void bpa_clear(){pair_count=0;}
int bpa_count(){if(pairing){const uint8_t adv[]={17,9,'S','I','M',' ','p','e','r','i','p','h','e','r','a','l',' ','1'};ble_signatures_observe(adv,sizeof(adv),-55,lv_tick_get());const uint8_t hid[]={3,3,0x12,0x18};ble_signatures_observe(hid,sizeof(hid),-55,lv_tick_get());}return pair_count;}
bool bpa_get(int i,BpaDevice* out){
 if(!out||i<0||i>=pair_count)return false;
 *out={};out->mac[0]=2;out->mac[5]=uint8_t(i+1);out->rssi=-45-i*20;
 std::snprintf(out->name,sizeof(out->name),"SIM peripheral %d",i+1);
 out->addr=i?BPA_ADDR_RPA:BPA_ADDR_PUBLIC;out->connectable=true;
 out->risk=i?BPA_RISK_LOW:BPA_RISK_HIGH;out->hid=!i;out->limited_disc=!i;
 const uint8_t adv[]={3,3,0x12,0x18};if(!i){memcpy(out->raw,adv,sizeof(adv));out->raw_len=sizeof(adv);out->signature_mask=ble_builtin_matches(adv,sizeof(adv));}return true;
}
bool bpa_get_by_mac(const uint8_t mac[6],BpaDevice* out){BpaDevice d{};for(int i=0;i<pair_count;++i)if(bpa_get(i,&d)&&!memcmp(d.mac,mac,6)){*out=d;return true;}return false;}
const char* bpa_tags(const BpaDevice* d,char* out,int n){std::snprintf(out,n,"SIM - %s",d->hid?"PAIRING - HID - public":"private address");return out;}
