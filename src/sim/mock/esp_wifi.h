#pragma once
#include "WiFi.h"
enum wifi_ps_type_t { WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM };
inline bool sim_wifi_ignore_write=false,sim_wifi_fail_read=false;
inline int esp_wifi_get_ps(wifi_ps_type_t* ps){
    if(sim_wifi_fail_read)return -1;
    *ps=WiFi.modem_max?WIFI_PS_MAX_MODEM:WiFi.modem_sleep?WIFI_PS_MIN_MODEM:WIFI_PS_NONE;
    return 0;
}
inline int esp_wifi_set_ps(wifi_ps_type_t ps){
    if(WiFi.fail_power_change)return -1;
    ++WiFi.power_changes;
    if(sim_wifi_ignore_write)return 0;
    WiFi.modem_sleep=ps!=WIFI_PS_NONE;
    WiFi.modem_max=ps==WIFI_PS_MAX_MODEM;
    return 0;
}
inline bool sim_wifi_reconnect_success=false,sim_wifi_reconnect_error=false;
inline int esp_wifi_connect(){
    ++WiFi.reconnect_calls;
    if(sim_wifi_reconnect_error)return -1;
    if(sim_wifi_reconnect_success)WiFi.connected=true;
    return 0;
}
enum {WIFI_IF_STA}; enum wifi_second_chan_t {WIFI_SECOND_CHAN_NONE};
inline int esp_wifi_get_mode(wifi_mode_t* p){*p=WiFi.current;return 0;}
inline int esp_wifi_get_mac(int,uint8_t* p){for(int i=0;i<6;++i)p[i]=i;return 0;}
inline int esp_wifi_get_max_tx_power(int8_t* p){*p=40;return 0;}
inline int esp_wifi_get_channel(uint8_t* p,wifi_second_chan_t* s){*p=6;*s=WIFI_SECOND_CHAN_NONE;return 0;}

// In-memory SDK facade. Never opens a socket or a wireless interface.
enum wifi_promiscuous_pkt_type_t {WIFI_PKT_MGMT,WIFI_PKT_CTRL,WIFI_PKT_DATA};
struct wifi_promiscuous_pkt_t {struct {int sig_len=128; int8_t rssi=-55;} rx_ctrl;};
struct wifi_promiscuous_filter_t {uint32_t filter_mask;};
constexpr uint32_t WIFI_PROMIS_FILTER_MASK_ALL=0xffffffff;
inline void (*sim_promisc_cb)(void*,wifi_promiscuous_pkt_type_t)=nullptr;
inline bool sim_promisc_enabled=false;
inline int esp_wifi_scan_stop(){return 0;}
inline int esp_wifi_get_promiscuous(bool* v){*v=sim_promisc_enabled;return 0;}
inline int esp_wifi_set_promiscuous(bool v){sim_promisc_enabled=v;return 0;}
inline int esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t*){return 0;}
inline void sim_wifi_sample(uint32_t us){
 if(sim_promisc_enabled&&sim_promisc_cb&&(us/200)%7<3){wifi_promiscuous_pkt_t p;sim_promisc_cb(&p,WIFI_PKT_DATA);}
}
inline int esp_wifi_set_promiscuous_rx_cb(void (*cb)(void*,wifi_promiscuous_pkt_type_t)){
 sim_promisc_cb=cb;sim_micro_tick=cb?sim_wifi_sample:nullptr;return 0;
}
inline int esp_wifi_set_channel(int ch,wifi_second_chan_t){
 if(sim_promisc_enabled && sim_promisc_cb){wifi_promiscuous_pkt_t p; p.rx_ctrl.rssi=-35-ch*3; for(int i=0;i<ch*2;++i)sim_promisc_cb(&p,WIFI_PKT_DATA);} return 0;
}
inline int esp_wifi_stop(){return 0;}
inline int esp_wifi_deinit(){return 0;}
