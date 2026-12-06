#include "../../network_access.h"
#include "../../subghz_manager.h"
#include "../../radio_manager.h"
#include "../../lora_screen.h"
#include "tool_policy.h"
#include "../../pager.h"
#include "../../adsb.h"
#include "../../mic_rec.h"
#include "../../audio_manager.h"
#include <lvgl.h>
#include "SD.h"
#include <cstdio>
#include <cstring>
namespace { bool p=false,scan=false,d=false,m=false; float freq=433.92f; PagerMode mode=PAGER_POCSAG_1200; uint32_t start=0,elapsed=0,seq=0; }

bool pager_start(float f,PagerMode v){
    if(!radio_mode_allows(RadioKind::LoRa)||!tool_policy_enabled("Pager")||subghz_active()||lora_screen_is_powered())return false;if(!sx1262_power_acquire())return false;freq=f;mode=v;p=true;scan=false;return true;}
void pager_stop(){p=scan=false;sx1262_power_release_if_idle();}
bool pager_is_running(){return p;}
float pager_get_freq(){return freq;}
PagerMode pager_get_mode(){return mode;}
void pager_set_mode(PagerMode v){mode=v;}
int16_t pager_last_error(){return 0;}
void pager_bg_tick(){}
int pager_get_msg_count(){return 0;}
const PagerMsg* pager_get_msg(int){return nullptr;}
void pager_clear_msgs(){}
bool pager_start_scanner(PagerMode v){
    if(!tool_policy_enabled("Pager"))return false;if(!pager_start(freq,v))return false;scan=true;return true;}
bool pager_is_scanning_all(){return scan;}
int pager_scan_freq_count(){return 3;}
float pager_scan_freq_at(int){return freq;}
int pager_scan_current_idx(){return 0;}
bool pager_transmit_pocsag(uint32_t,PagerFunc,const char*,PagerMode,float){return false;}
bool pager_transmit_flex(uint32_t,const char*,float){return false;}
void adsb_start(){
    if(!tool_policy_enabled("tool:api/adsb")||!network_access_external("ADS-B Radar","opendata.adsb.fi","HTTPS"))return;d=true;++seq;}
void adsb_stop(){d=false;++seq;}
bool adsb_is_running(){if(d&&!network_access_enabled())d=false;return d;}
int adsb_get(AdsbAircraft* out,int max){if(!d||max<1)return 0;*out={"SIM001","000001",0,0,12000,220,90,3,45,false};return 1;}
int adsb_count(){return d?1:0;}
AdsbStatus adsb_status(){return !network_access_enabled()?ADSB_INTERNET_BLOCKED:d?ADSB_OK:ADSB_IDLE;}
const char* adsb_status_text(){return !network_access_enabled()?"Internet access OFF":d?"Simulated traffic":"Idle";}
uint32_t adsb_age_ms(){return 0;}
uint32_t adsb_seq(){return seq;}
bool adsb_center(float* lat,float* lon){*lat=0;*lon=0;return d;}
namespace { int range=10; }
int adsb_range_nm(){return range;}
void adsb_cycle_range(){range=range==40?10:range*2;++seq;}
static uint32_t mic_session=0;
static bool voice_capture=false;
static uint32_t mic_token=0;
void mic_rec_start(){
    if(!tool_policy_enabled("Mic Rec"))return;if(!m){mic_token=audio_acquire(AudioClient::Recorder);if(!mic_token)return;voice_capture=false;++mic_session;start=lv_tick_get();elapsed=0;m=true;}}
void mic_rec_stop(){if(m){elapsed=lv_tick_get()-start;m=false;audio_release(voice_capture?AudioClient::Assist:AudioClient::Recorder,mic_token);auto f=SD.open("/Recordings/SIM.wav",FILE_WRITE);std::string wav(32044,0);std::memcpy(wav.data(),"RIFF",4);std::memcpy(wav.data()+8,"WAVE",4);f.write((const uint8_t*)wav.data(),wav.size());}}
void mic_rec_toggle(){if(m){if(!voice_capture)mic_rec_stop();}else mic_rec_start();}
bool mic_rec_is_voice(){return m&&voice_capture;}
bool mic_rec_is_recording(){return m;}
bool mic_rec_start_voice(){
    if(!tool_policy_enabled("Assist")||m)return false;mic_token=audio_acquire(AudioClient::Assist);if(!mic_token)return false;voice_capture=true;++mic_session;start=lv_tick_get();elapsed=0;m=true;return true;}
bool mic_rec_saved(){return !m && elapsed>0;}
uint32_t mic_rec_session(){return mic_session;}
bool mic_rec_copy_path(char* out,size_t n){if(!out || !n)return false;snprintf(out,n,"%s",mic_rec_last_path());return true;}
uint32_t mic_rec_elapsed_ms(){return m?lv_tick_get()-start:elapsed;}
size_t mic_rec_bytes(){return mic_rec_elapsed_ms()*32ULL;}
int mic_rec_level(){return m?35:0;}
const char* mic_rec_last_path(){return "/Recordings/SIM.wav";}
const char* mic_rec_status_text(){return m?"Simulated recording":"Idle";}
