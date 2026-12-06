#include "../../src/radio_control.h"
#include "../../src/gps_manager.h"
#include "../../src/nfc_manager.h"
#include "../../src/spi_bus_manager.h"
#include "../../src/timezone.h"
#include <Preferences.h>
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
    for(auto k:{K::Wifi,K::Bluetooth,K::LoRa,K::Gps,K::Nfc})CHECK(radio_mode(k)==M::OnDemand&&!radio_control_powered(k));
    // Old three-byte preference record is preserved; the new entries default.
    {Preferences p;CHECK(p.begin("radio_modes",false));uint8_t old[]={0,2,1};
     CHECK(p.putBytes("modes",old,sizeof(old))==sizeof(old));p.end();}
    radio_control_load();
    CHECK(radio_mode(K::Wifi)==M::OnDemand&&radio_mode(K::Bluetooth)==M::Off&&radio_mode(K::LoRa)==M::On);
    CHECK(radio_mode(K::Gps)==M::OnDemand&&radio_mode(K::Nfc)==M::OnDemand);
    CHECK(radio_control_set_mode(K::LoRa,M::OnDemand));
    CHECK(gps_manager_acquire(GpsClient::Car)&&gps_manager_acquire(GpsClient::Map));
    CHECK(radio_control_set_mode(K::Gps,M::On)&&gps_manager_has_owner(GpsClient::Manual));
    gps_manager_release(GpsClient::Car);CHECK(radio_control_set_mode(K::Gps,M::OnDemand));
    CHECK(gps_manager_powered()&&gps_manager_has_owner(GpsClient::Map)&&!gps_manager_has_owner(GpsClient::Manual));
    gps_manager_pause_foreground();CHECK(!gps_manager_powered());
    CHECK(radio_control_set_mode(K::Gps,M::Off));gps_manager_resume_foreground();
    for(unsigned i=0;i<unsigned(GpsClient::Count);++i)CHECK(!gps_manager_acquire(GpsClient(i)));
    CHECK(!gps_manager_powered()&&!timezone_sync_now());
    meshtastic_set_position_sharing(true,60000);CHECK(!meshtastic_position_sharing_enabled());
    CHECK(radio_control_set_mode(K::Gps,M::OnDemand));
    CHECK(gps_manager_acquire(GpsClient::TimeSync)&&gps_manager_powered());
    gps_manager_release(GpsClient::TimeSync);CHECK(!gps_manager_powered());
    CHECK(radio_control_set_mode(K::Gps,M::On)&&gps_manager_powered());
    CHECK(gps_manager_acquire(GpsClient::Survey));gps_manager_release(GpsClient::Survey);
    CHECK(gps_manager_powered());
    CHECK(spi_bus_lifecycle_begin());
    CHECK(radio_control_set_mode(K::Nfc,M::On)&&!nfc_reader_powered());
    spi_bus_lifecycle_end();pump();CHECK(nfc_reader_manual_powered());
    auto id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id&&nfc_reader_powered());
    CHECK(radio_control_set_mode(K::Nfc,M::OnDemand));
    CHECK(nfc_reader_status(id)==NfcReadStatus::Pending&&!nfc_reader_manual_powered()&&nfc_reader_powered());
    nfc_reader_tick();NfcReadResult result;CHECK(nfc_reader_take(id,result)&&!nfc_reader_powered());
    CHECK(nfc_reader_acquire(NfcOwner::Writer));CHECK(radio_control_set_mode(K::Nfc,M::On));
    CHECK(nfc_reader_manual_powered());nfc_reader_release(NfcOwner::Writer);CHECK(nfc_reader_powered());
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);
    CHECK(radio_control_set_mode(K::Nfc,M::Off)&&!nfc_reader_powered());
    CHECK(nfc_reader_take(id,result)&&result.status==NfcReadStatus::Cancelled);
    for(auto owner:{NfcOwner::Reader,NfcOwner::Writer,NfcOwner::Mifare,NfcOwner::Emulator})CHECK(!nfc_reader_acquire(owner));
    CHECK(!nfc_reader_request(NfcReadMode::CardInfo)&&!nfc_reader_set_powered(true));
    CHECK(radio_control_set_mode(K::Nfc,M::OnDemand));
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id&&nfc_reader_powered());nfc_reader_tick();
    CHECK(nfc_reader_take(id,result)&&!nfc_reader_powered());
    // GPS and NFC do not participate in the WiFi/BLE SRAM conflict.
    CHECK(radio_control_set_mode(K::Nfc,M::On)&&nfc_reader_powered()&&gps_manager_powered());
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
    gps_manager_force_off();nfc_reader_stop_all();
    CHECK(radio_mode(K::Gps)==M::On&&radio_mode(K::Nfc)==M::On);
    radio_control_begin(true);pump();CHECK(!sx1262_powered()&&!gps_manager_powered()&&!nfc_reader_powered());
    CHECK(radio_control_set_mode(K::Gps,M::On)&&gps_manager_powered());
    CHECK(radio_control_set_mode(K::Nfc,M::On)&&nfc_reader_powered());
    CHECK(radio_control_set_mode(K::Gps,M::OnDemand)&&!gps_manager_powered());
    CHECK(radio_control_set_mode(K::Nfc,M::OnDemand)&&!nfc_reader_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::On));CHECK(sx1262_powered());
    CHECK(radio_control_set_mode(K::LoRa,M::OnDemand));CHECK(!sx1262_powered());
    lv_deinit();return 0;
}
