#include "../../src/radio_control.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/wifi_manager.h"
#include "../../src/subghz_manager.h"
#include "../../src/meshtastic.h"
#include "../../src/pager.h"
#include "../../src/scan_radio.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include <LilyGoLib.h>
#include <array>
#include <cstdio>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#c);return 1;}}while(0)
namespace {
std::array<uint16_t,410*32> buffer{};
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
void scan(esp_ble_gap_cb_param_t*){}
void pump(){lv_tick_inc(600);sim::tick();}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    sim::initialize_screens(sim::create_clock());
    using K=RadioKind;using M=RadioMode;
    for(auto k:{K::Wifi,K::Bluetooth,K::LoRa})CHECK(radio_mode(k)==M::OnDemand&&!radio_control_powered(k));
    CHECK(radio_control_set_mode(K::Bluetooth,M::On));
    CHECK(bluetooth_manager_powered()&&bluetooth_manager_manual_powered());
    CHECK(ble_scan_add(scan));ble_scan_remove(scan);CHECK(bluetooth_manager_powered());
    CHECK(ble_scan_add(scan));CHECK(radio_control_set_mode(K::Bluetooth,M::OnDemand));
    CHECK(bluetooth_manager_powered()&&!bluetooth_manager_manual_powered());ble_scan_remove(scan);
    CHECK(!bluetooth_manager_powered());
    CHECK(ble_scan_add(scan));CHECK(radio_control_set_mode(K::Bluetooth,M::Off));
    CHECK(!bluetooth_manager_powered()&&!ble_scan_active()&&!ble_scan_add(scan)&&!ble_stack_acquire());
    CHECK(radio_control_set_mode(K::Wifi,M::On));CHECK(wifi_manager_powered());
    CHECK(radio_control_set_mode(K::Bluetooth,M::On));CHECK(!bluetooth_manager_powered());
    CHECK(radio_mode(K::Bluetooth)==M::On);
    CHECK(radio_control_set_mode(K::Wifi,M::Off));pump();
    CHECK(!wifi_manager_powered()&&bluetooth_manager_powered());
    CHECK(!wifi_discovery_start()&&!wifi_manager_set_powered(true));
    CHECK(radio_control_set_mode(K::Bluetooth,M::OnDemand));CHECK(!bluetooth_manager_powered());
    CHECK(radio_control_set_mode(K::Wifi,M::OnDemand));
    CHECK(wifi_discovery_start());CHECK(wifi_manager_powered());
    CHECK(radio_control_set_mode(K::Wifi,M::Off));CHECK(!wifi_manager_powered());
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Cancelled);
    CHECK(radio_control_set_mode(K::LoRa,M::On));
    CHECK(sx1262_powered()&&!meshtastic_is_active()&&!subghz_active());
    meshtastic_set_active(true);CHECK(meshtastic_is_active()&&sx1262_powered());
    meshtastic_set_active(false);CHECK(sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::OnDemand));CHECK(!sx1262_powered());
    CHECK(pager_start(915,PAGER_POCSAG_1200));CHECK(sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::Off));CHECK(!pager_is_running()&&!sx1262_powered());
    meshtastic_set_active(true);CHECK(!meshtastic_is_active());
    CHECK(radio_control_set_mode(K::LoRa,M::OnDemand));meshtastic_set_active(true);
    CHECK(sx1262_powered()&&meshtastic_is_active());
    meshtastic_set_active(false);CHECK(!sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::On));CHECK(sx1262_powered());
    // Simulate a boot after rail reset. Load stored preferences; recovery
    // preserves the mode, yet does not power devices automatically.
    sx1262_power_boot_off();radio_set_mode_policy(K::LoRa,M::Off);radio_control_load();
    CHECK(radio_mode(K::LoRa)==M::On&&radio_mode(K::Wifi)==M::Off);
    radio_control_begin(true);pump();CHECK(!sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::On));CHECK(sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::OnDemand));CHECK(!sx1262_powered());
    lv_deinit();return 0;
}
