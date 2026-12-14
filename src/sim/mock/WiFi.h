#pragma once
#include "Arduino.h"
enum wifi_mode_t {WIFI_MODE_NULL,WIFI_MODE_STA,WIFI_MODE_AP,WIFI_MODE_APSTA};
constexpr auto WIFI_OFF=WIFI_MODE_NULL; constexpr auto WIFI_STA=WIFI_MODE_STA;
enum {WL_CONNECTED=3,WL_DISCONNECTED=6};
struct IPAddress {String toString()const{return "192.0.2.10";} uint32_t raw=0x0a0200c0; IPAddress()=default; explicit IPAddress(uint32_t v):raw(v){} explicit operator uint32_t()const{return raw;}unsigned operator[](int i)const{return (raw>>(8*i))&255;}};
using wifi_auth_mode_t=int;
constexpr int WIFI_AUTH_WPA3_PSK=6,WIFI_AUTH_WPA2_WPA3_PSK=7;
struct SimWiFi {void persistent(bool){} bool reconnect_enabled=false; bool getAutoReconnect(){return reconnect_enabled;} bool setAutoReconnect(bool on){reconnect_enabled=on;return true;} bool modem_sleep=true; bool modem_max=false; bool fail_power_change=false; unsigned power_changes=0,reconnect_calls=0; void setSleep(bool on){modem_max=false;modem_sleep=on;} IPAddress subnetMask()const{return IPAddress(0x00ffffff);} IPAddress gatewayIP()const{return IPAddress(0x010200c0);} uint8_t* BSSID(int=0){static uint8_t mac[]={2,0,0,0,0,1};return mac;} wifi_mode_t getMode() const{return current;} wifi_mode_t current=WIFI_MODE_NULL; bool mode(wifi_mode_t v){current=v;if(v==WIFI_OFF)connected=false;return true;} bool connected=false; String ssid="SIM"; void disconnect(bool=false,bool=false){connected=false;} int status()const{return connected?WL_CONNECTED:WL_DISCONNECTED;} void begin(const char* s,const char* =nullptr){ssid=s;connected=true;} String SSID(int=-1)const{return ssid;} int scan_result=1; bool scan_passive=false; void scanDelete(){} int scanNetworks(bool,bool=false,bool passive=false,uint32_t=300){scan_passive=passive;return scan_result;} int scanComplete(){return scan_result;} int channel(int=0)const{return 6;} wifi_auth_mode_t encryptionType(int)const{return WIFI_AUTH_WPA3_PSK;} IPAddress localIP()const{return {};} int RSSI(int=-1)const{return -55;} int softAPgetStationNum()const{return 0;}};
inline SimWiFi WiFi;

constexpr int WIFI_SCAN_FAILED=-2,WIFI_AUTH_OPEN=0;
