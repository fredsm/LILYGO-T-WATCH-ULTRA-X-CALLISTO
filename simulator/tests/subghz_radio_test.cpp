#include "../../src/subghz_manager.h"
#include "../../src/scan_radio.h"
#include "../../src/radio_manager.h"
#include "../../src/lora_screen.h"
#include "../../src/pager.h"
#include "../../src/lora_radio_screen.h"
#include "../../src/subghz_radio_screen.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include <LilyGoLib.h>
#include <array>
#include <cstdio>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#c);return 1;}}while(0)
namespace {
std::array<uint16_t,410*32> buffer{};
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
int begin(SubGhzOwner who,float freq=915){
    return subghz_begin(who,who==SubGhzOwner::LoRa,freq,7,125,5,4.8f,10,156.2f,true,2);
}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    sim::initialize_screens(sim::create_clock());
    using O=SubGhzOwner;
    lora_radio_screen_show();CHECK(lora_radio_screen_is_active());
    CHECK(!subghz_active()); // opening dashboard must never transmit/retune
    CHECK(begin(O::LoRa)==0);
    CHECK(subghz_owns(O::LoRa)&&begin(O::SubGhz)!=0);
    CHECK(!pager_start(152.24f,PAGER_POCSAG_1200));
    lora_screen_set_powered(true);CHECK(!lora_screen_is_powered());
    uint8_t packet[]={1,2,3};
    CHECK(subghz_start_tx(O::LoRa,packet,sizeof(packet))==0);
    CHECK(subghz_reading(O::LoRa).transmitting);
    subghz_poll(O::LoRa);CHECK(!subghz_reading(O::LoRa).transmitting);
    CHECK(subghz_reading(O::LoRa).result==0);
    subghz_release(O::SubGhz);CHECK(subghz_owns(O::LoRa));
    sim::show_home();CHECK(!subghz_active());
    lora_screen_set_powered(true);CHECK(lora_screen_is_powered());
    CHECK(begin(O::Scanner)!=0);CHECK(lora_screen_is_powered());
    lora_screen_set_powered(false);CHECK(!lora_screen_is_powered());
    CHECK(pager_start(152.24f,PAGER_POCSAG_1200));
    CHECK(begin(O::SubGhz)!=0);CHECK(pager_is_running());pager_stop();
    subghz_radio_screen_show();CHECK(subghz_radio_screen_is_active());
    CHECK(begin(O::SubGhz,433.92f)==0);
    CHECK(subghz_start_tx(O::SubGhz,packet,sizeof(packet))!=0);
    CHECK(subghz_owns(O::SubGhz));sim::show_home();CHECK(!subghz_active());
    CHECK(begin(O::LoRa,961)!=0);CHECK(!subghz_active());
    RadioSelection selection;selection.wifi=false;selection.ble=false;selection.lora=true;selection.fsk=true;
    CHECK(scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Analyze));
    CHECK(subghz_owns(O::Observation)&&radio.receiving&&radio.lora_modulation);
    radio.inject_packet();scan_radio_tick();CHECK(scan_radio_observation().lora==1&&scan_radio_observation().fsk==0);
    CHECK(subghz_reading(O::Observation).payload[0]==0);
    CHECK(subghz_start_tx(O::Observation,packet,sizeof(packet))!=0);
    CHECK(!scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Survey));
    CHECK(!lora_screen_is_powered());
    lv_tick_inc(2600);scan_radio_tick();CHECK(subghz_owns(O::Observation)&&radio.receiving&&!radio.lora_modulation);
    radio.inject_packet();scan_radio_tick();CHECK(scan_radio_observation().lora==1&&scan_radio_observation().fsk==1);
    scan_radio_stop();CHECK(!subghz_active()&&!scan_radio_running()&&!radio.receiving);
    CHECK(begin(O::LoRa)==0);
    CHECK(!scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Analyze));
    CHECK(subghz_owns(O::LoRa));subghz_release(O::LoRa);
    CHECK(scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Analyze));
    lv_tick_inc(SCAN_RADIO_SESSION_MS);scan_radio_tick();CHECK(!subghz_active()&&!scan_radio_running());
    CHECK(scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Survey,900000));
    lv_tick_inc(60000);scan_radio_tick();CHECK(scan_radio_owned(ScanRadioClient::Survey));
    lv_tick_inc(840000);scan_radio_tick();CHECK(!scan_radio_running()&&!subghz_active());
    CHECK(scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Analyze,900000));
    lv_tick_inc(60000);scan_radio_tick();CHECK(!scan_radio_running());
    selection.wifi=true;selection.ble=true;
    CHECK(scan_radio_start(selection,nullptr,nullptr,ScanRadioClient::Analyze));
    CHECK(wifi_beacon_active()&&!ble_scan_active()&&subghz_owns(O::Observation));
    lv_tick_inc(2800);scan_radio_tick();
    CHECK(!wifi_beacon_active()&&ble_scan_active()&&subghz_owns(O::Observation));
    scan_radio_stop();CHECK(!wifi_beacon_active()&&!ble_scan_active()&&!subghz_active());
    lv_deinit();return 0;
}
