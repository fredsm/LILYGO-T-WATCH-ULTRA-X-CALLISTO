#include "../../src/bluetooth_manager.h"
#include "../../src/ble_nimble_host.h"
#include "../../src/radio_manager.h"
#include "../../src/memory_manager.h"
#include <WiFi.h>
#include <cstdio>
#include <cstring>

// Link only the same core manager, policy, and simulated NimBLE adapter.
static uint32_t ticks=0;
extern "C" uint32_t lv_tick_get(){return ticks;}
bool wifi_beacon_active(){return false;}
namespace {
unsigned a=0,b=0;
esp_ble_gap_cb_param_t last{};
void first(esp_ble_gap_cb_param_t* p){++a;last=*p;}
void second(esp_ble_gap_cb_param_t*){++b;}
void third(esp_ble_gap_cb_param_t*){}
void fourth(esp_ble_gap_cb_param_t*){}
void fifth(esp_ble_gap_cb_param_t*){}
}
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#c);return 1;}}while(0)
int main(){
    using K=RadioKind;using M=RadioMode;
    radio_manager_init();
    CHECK(!bluetooth_manager_powered());
    ble_host_sim_fail(true,false,false);
    CHECK(!ble_scan_add(first)&&!ble_scan_active()&&!bluetooth_manager_powered());
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    ble_host_sim_fail(false,false,false);
    sim_heap_mock::fail_psram=true;
    CHECK(!ble_scan_add(first)&&!bluetooth_manager_powered());
    sim_heap_mock::fail_psram=false;
    CHECK(bluetooth_manager_set_powered(true)&&bluetooth_manager_ready());
    CHECK(!ble_scan_confirmed());
    ble_host_sim_fail(false,true,false);
    CHECK(!ble_scan_add(first)&&!ble_scan_active()&&bluetooth_manager_powered());
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    ble_host_sim_fail(false,false,false);
    CHECK(ble_scan_add(first)&&ble_scan_add(first)&&ble_scan_add(second));
    CHECK(ble_scan_consumer_count()==2&&ble_scan_confirmed());
    bluetooth_manager_tick();a=b=0; // Discard the simulator's initial fixture.
    BleAdvertisement r{};r.address[0]=0x12;r.address[5]=0xAB;r.address_type=1;
    r.event_type=3;r.rssi=-77;r.length=4;r.data[0]=3;r.data[1]=3;r.data[2]=0x0f;r.data[3]=0x18;
    ble_host_sim_report(r);
    CHECK(!a&&!b); // Host callback does not dispatch synchronously.
    bluetooth_manager_tick();
    CHECK(a==1&&b==1&&last.scan_rst.bda[0]==0x12&&last.scan_rst.bda[5]==0xAB);
    CHECK(last.scan_rst.adv_data_len==4&&!last.scan_rst.scan_rsp_len&&last.scan_rst.rssi==-77);
    CHECK(last.scan_rst.ble_addr_type==1&&last.scan_rst.ble_evt_type==3);
    CHECK(!memcmp(last.scan_rst.ble_adv,r.data,4));
    r.event_type=4;ble_host_sim_report(r);bluetooth_manager_tick();
    CHECK(last.scan_rst.scan_rsp_len==4&&!last.scan_rst.adv_data_len);
    const auto age=ble_scan_stats();
    ble_host_sim_report(r);ticks+=1001;bluetooth_manager_tick();
    CHECK(ble_scan_stats().expired==age.expired+1&&ble_scan_stats().delivered==age.delivered);
    r.event_type=3;
    auto before=ble_scan_stats();
    for(int i=0;i<100;++i)ble_host_sim_report(r);
    auto full=ble_scan_stats();
    CHECK(full.accepted-before.accepted==64&&full.dropped-before.dropped==36);
    bluetooth_manager_tick();
    CHECK(ble_scan_stats().delivered-full.delivered==16);
    // Membership change discards old reports rather than replaying to a new owner.
    ble_scan_remove(second);unsigned old_a=a,old_b=b;
    bluetooth_manager_tick();CHECK(a==old_a&&b==old_b);
    CHECK(ble_scan_add(second)&&ble_scan_add(third)&&ble_scan_add(fourth)&&!ble_scan_add(fifth));
    CHECK(!ble_exclusive_acquire()&&!ble_advertiser_acquire());
    ble_scan_remove(first);ble_scan_remove(second);ble_scan_remove(third);ble_scan_remove(fourth);
    CHECK(!ble_scan_active()&&!ble_scan_confirmed()&&bluetooth_manager_ready());
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(ble_stack_acquire());
    CHECK(!bluetooth_manager_set_powered(false)&&bluetooth_manager_powered());
    ble_stack_release();CHECK(!bluetooth_manager_powered());
    WiFi.mode(WIFI_STA);WiFi.connected=true;
    CHECK(!ble_scan_add(first)&&WiFi.status()==WL_CONNECTED&&!bluetooth_manager_powered());
    WiFi.mode(WIFI_OFF);
    CHECK(ble_scan_add(first));
    radio_set_mode_policy(K::Bluetooth,M::Off);
    ble_host_sim_fail(false,false,true);
    bluetooth_manager_drain();
    CHECK(!ble_scan_active()&&bluetooth_manager_powered()&&!bluetooth_manager_ready());
    CHECK(!ble_scan_add(first)&&!ble_stack_acquire());
    ble_host_sim_fail(false,false,false);
    bluetooth_manager_drain();CHECK(!bluetooth_manager_powered());
    radio_set_mode_policy(K::Bluetooth,M::Auto);
    CHECK(ble_stack_acquire());
    radio_manager_suspend(true);
    CHECK(!ble_scan_add(first)&&bluetooth_manager_shutdown()&&!bluetooth_manager_powered());
    radio_manager_suspend(false);
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    return 0;
}
