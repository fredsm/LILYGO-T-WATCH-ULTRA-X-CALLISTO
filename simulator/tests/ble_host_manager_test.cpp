#include "../../src/bluetooth_manager.h"
#include "../../src/ble_nimble_host.h"
#include "../../src/ble_gatt_inspector.h"
#include "../../src/ble_smart_link_gatt.h"
#include "../../src/ble_link_power.h"
#include "../../src/mouse_hid.h"
#include "hardware.hpp"
#include "../../src/radio_manager.h"
#include "../../src/memory_manager.h"
#include <WiFi.h>
#include <cstdio>
#include <cstring>

// Link only the same core manager, policy, and simulated NimBLE adapter.
static uint32_t ticks=0;
extern "C" uint32_t lv_tick_get(){return ticks;}
bool wifi_beacon_active(){return false;}
bool radio_control_driver_busy(){return false;}
bool tool_policy_enabled(const char*){return true;}
int status_cache_battery_percent(){return 75;}
namespace {
unsigned a=0,b=0;
BleAdvertisement last{};
void first(const BleAdvertisement* p){++a;last=*p;}
void second(const BleAdvertisement*){++b;}
void third(const BleAdvertisement*){}
void fourth(const BleAdvertisement*){}
void fifth(const BleAdvertisement*){}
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
    CHECK(a==1&&b==1&&last.address[0]==0x12&&last.address[5]==0xAB);
    CHECK(last.length==4&&!last.scan_response()&&last.rssi==-77);
    CHECK(last.address_type==1&&last.event_type==3);
    CHECK(!memcmp(last.data,r.data,4));
    r.event_type=4;ble_host_sim_report(r);bluetooth_manager_tick();
    CHECK(last.length==4&&last.scan_response());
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
    CHECK(!ble_exclusive_acquire(BleOwner::Mouse)&&!ble_exclusive_acquire(BleOwner::TestAdvertisement));
    CHECK(!ble_scan_promote(first,BleOwner::GattExplorer));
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
    // Controller-owned finite advertising, failure recovery and manual claim.
    const uint8_t data[]={2,1,6};
    CHECK(bluetooth_manager_set_powered(true));
    CHECK(!ble_advertiser_start(BleOwner::TestAdvertisement,data,sizeof(data),100,30001));
    ble_host_sim_advertising_failure(true,false);
    CHECK(!ble_advertiser_start(BleOwner::TestAdvertisement,data,sizeof(data),100,30000));
    CHECK(!bluetooth_manager_exclusive_active()&&bluetooth_manager_ready());
    ble_host_sim_advertising_failure(false,false);
    CHECK(ble_advertiser_start(BleOwner::TestAdvertisement,data,sizeof(data),100,30000));
    CHECK(!ble_scan_add(first)&&!ble_exclusive_acquire(BleOwner::Mouse));
    CHECK(ble_advertiser_active(BleOwner::TestAdvertisement));
    ticks+=30001;CHECK(!ble_advertiser_active(BleOwner::TestAdvertisement));
    ble_host_sim_advertising_failure(false,true);
    CHECK(!ble_exclusive_release(BleOwner::TestAdvertisement)&&bluetooth_manager_exclusive_active());
    ble_host_sim_advertising_failure(false,false);
    ticks+=1001;bluetooth_manager_tick();
    CHECK(!bluetooth_manager_exclusive_active()&&bluetooth_manager_ready());
    CHECK(ble_advertiser_start(BleOwner::RemoteIdTest,data,sizeof(data),100,1000));
    ticks+=1001;bluetooth_manager_tick();
    CHECK(!bluetooth_manager_exclusive_active()&&bluetooth_manager_ready());
    CHECK(ble_scan_add(first)&&ble_scan_add(second));
    CHECK(!ble_inspect_begin(first,r.address,r.address_type));
    ble_scan_remove(second);
    CHECK(ble_inspect_begin(first,r.address,r.address_type));
    CHECK(!ble_scan_active()&&ble_exclusive_owner()==BleOwner::GattExplorer);
    CHECK(!ble_advertiser_start(BleOwner::RemoteIdTest,data,sizeof(data),100,1000));
    ble_inspect_tick();CHECK(ble_inspect_status()==BleInspectStatus::Complete);
    BleInspectLine row{};CHECK(ble_inspect_next(row)&&!strcmp(row.text,"SVC 0x180F"));
    ble_inspect_tick();CHECK(!bluetooth_manager_exclusive_active()&&bluetooth_manager_ready());
    ble_inspect_stop();CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(bluetooth_manager_set_powered(false));
    // Native-handle policy: an explicit authenticated fixture, not just host readiness.
    CHECK(ble_stack_acquire());
    CHECK(!ble_link_attach(7));
    ble_host_sim_set_authenticated(7);
    const auto token=ble_link_attach(7);CHECK(token&&!ble_link_attach(8));
    ble_link_tick(ticks,false);CHECK(sim_link_request.handle==7&&sim_link_request.minimum==36);
    ble_link_result(8,true,40,0);ble_link_tick(ticks,false);CHECK(ble_link_stats().pending);
    ble_link_result(7,true,40,0);ble_link_tick(ticks,false);CHECK(ble_link_stats().applied==BleInterval::Normal);
    CHECK(ble_link_activity(token,BleTraffic::Idle));ticks+=5001;
    ble_link_tick(ticks,true);CHECK(sim_link_request.minimum==120&&sim_link_request.latency==2);
    ble_host_sim_set_authenticated(0xffff);ble_link_tick(ticks,true);CHECK(!ble_link_active());
    ble_stack_release();CHECK(!bluetooth_manager_powered());
    // Actual shared Mouse state machine with fixture-only link events.
    sim::hardware.mouse_connected=false;CHECK(mouse_hid_start());
    CHECK(!ble_scan_add(first)&&!mouse_hid_is_connected());
    mouse_hid_idle(true);mouse_hid_tick();mouse_hid_tick();mouse_hid_tick();
    CHECK(mouse_hid_slow_advertising());
    sim::hardware.mouse_connected=true;mouse_hid_tick();
    CHECK(mouse_hid_is_connected()&&ble_host_connections()==1&&!mouse_hid_slow_advertising());
    mouse_hid_click(1);ticks+=20;mouse_hid_tick();
    sim::hardware.mouse_connected=false;mouse_hid_tick();mouse_hid_tick();
    CHECK(!mouse_hid_is_connected()&&ble_host_connections()==0);
    ble_host_sim_fail(false,false,true);mouse_hid_stop();CHECK(mouse_hid_is_stopping()&&bluetooth_manager_exclusive_active());
    ble_host_sim_fail(false,false,false);ticks+=1001;bluetooth_manager_tick();mouse_hid_tick();
    CHECK(!mouse_hid_is_running()&&!bluetooth_manager_powered()&&!bluetooth_manager_exclusive_active());
    // Stage 2A: stable wire contract, explicit no-data-yet capability flags.
    uint8_t caps[smart_link::capability_bytes]{};
    const uint8_t expected_caps[]={1,0,12,0,1,0,0,0,0,0,0,0};
    smart_link::encode_capabilities(caps);
    CHECK(!memcmp(caps,expected_caps,sizeof(caps)));
    smart_link::Capabilities decoded{};
    CHECK(smart_link::decode_capabilities(caps,sizeof(caps),decoded));
    CHECK(!smart_link::decode_capabilities(caps,sizeof(caps)-1,decoded));
    caps[0]=2;CHECK(!smart_link::decode_capabilities(caps,sizeof(caps),decoded));caps[0]=1;
    caps[4]=3;CHECK(!smart_link::decode_capabilities(caps,sizeof(caps),decoded));caps[4]=1;
    const uint8_t hello[]={1,1,1,0,0,0};
    smart_link::ControlHeader hdr{};
    CHECK(smart_link::decode_control(hello,sizeof(hello),hdr)&&hdr.request_id==1);
    CHECK(!smart_link::decode_control(hello,sizeof(hello)-1,hdr));
    // 2B/C: admission, bounded discovery, current local confirmation and
    // authenticated bond are all required. No automatic re-advertising.
    CHECK(ble_scan_add(first));
    CHECK(!smart_gatt_start()&&ble_scan_active());
    ble_scan_remove(first);
    sim_heap_mock::fail_psram=true;
    CHECK(!smart_gatt_start()&&!bluetooth_manager_powered());
    sim_heap_mock::fail_psram=false;
    smart_gatt_sim_fail_start(true);
    CHECK(!smart_gatt_start()&&!bluetooth_manager_powered());
    smart_gatt_sim_fail_start(false);
    CHECK(smart_gatt_start()&&ble_exclusive_owner()==BleOwner::SmartLinkSetup&&ble_host_advertising());
    CHECK(!ble_scan_add(first)&&!ble_exclusive_acquire(BleOwner::Mouse));
    CHECK(!smart_gatt_capabilities(12,caps));
    smart_gatt_sim_connect(12);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().state==SmartGattState::Securing);
    smart_gatt_sim_compare(42);smart_gatt_tick(true);
    auto prompt=smart_gatt_snapshot();
    CHECK(prompt.state==SmartGattState::Compare&&prompt.number==42);
    CHECK(!smart_gatt_confirm(prompt.generation-1,42,true));
    CHECK(!smart_gatt_confirm(prompt.generation,43,true));
    CHECK(!smart_gatt_capabilities(12,caps));
    CHECK(smart_gatt_confirm(prompt.generation,42,true));
    CHECK(!smart_gatt_confirm(prompt.generation,42,true));
    CHECK(!smart_gatt_capabilities(12,caps));
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().state==SmartGattState::Ready);
    CHECK(smart_gatt_capabilities(12,caps)&&!memcmp(caps,expected_caps,sizeof(caps)));
    CHECK(!smart_gatt_capabilities(13,caps));
    // The callback gates reads immediately (before UI receives disconnect).
    smart_gatt_sim_disconnect();CHECK(!smart_gatt_capabilities(12,caps));
    smart_gatt_tick(true);CHECK(!smart_gatt_active()&&!bluetooth_manager_powered());
    CHECK(smart_gatt_start());smart_gatt_sim_connect(12);smart_gatt_tick(true);
    smart_gatt_sim_compare(42);smart_gatt_tick(true);
    CHECK(!smart_gatt_confirm(prompt.generation,42,true)); // stale UI approval
    prompt=smart_gatt_snapshot();CHECK(smart_gatt_confirm(prompt.generation,42,false));
    CHECK(!smart_gatt_active()&&!smart_gatt_capabilities(12,caps));
    CHECK(smart_gatt_start());smart_gatt_sim_connect(1);smart_gatt_tick(true);
    smart_gatt_sim_unsupported_pairing();smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().end==SmartGattEnd::Security&&!smart_gatt_active());
    CHECK(smart_gatt_start());smart_gatt_sim_connect(1);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,false);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_gatt_capabilities(1,caps));
    CHECK(smart_gatt_start());smart_gatt_sim_connect(1);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true,15);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_gatt_capabilities(1,caps));
    CHECK(smart_gatt_start());smart_gatt_sim_connect(1);smart_gatt_tick(true);
    smart_gatt_sim_compare(123456);smart_gatt_tick(true);
    // Security completion must not bypass an outstanding local comparison.
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_gatt_capabilities(1,caps));
    CHECK(smart_gatt_start());smart_gatt_sim_connect(1);smart_gatt_tick(true);
    for(int i=0;i<9;++i)smart_gatt_sim_compare(123456);
    smart_gatt_tick(true);CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Driver);
    // Restored strong bonds still require explicit local test approval.
    CHECK(smart_gatt_start());smart_gatt_sim_connect(2);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    prompt=smart_gatt_snapshot();CHECK(prompt.state==SmartGattState::BondApproval);
    CHECK(!smart_gatt_capabilities(2,caps));
    CHECK(smart_gatt_confirm(prompt.generation,0,true)&&smart_gatt_capabilities(2,caps));
    smart_gatt_tick(false);CHECK(!smart_gatt_active()&&!smart_gatt_capabilities(2,caps));
    CHECK(smart_gatt_start());ticks+=60001;smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Timeout);
    CHECK(smart_gatt_start());smart_gatt_sim_connect(3);smart_gatt_tick(true);
    smart_gatt_sim_compare(123456);smart_gatt_tick(true);
    ticks+=30001;CHECK(!smart_gatt_confirm(smart_gatt_snapshot().generation,123456,true));
    smart_gatt_tick(true);CHECK(!smart_gatt_active());
    CHECK(smart_gatt_start());smart_gatt_sim_connect(3);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_confirm(smart_gatt_snapshot().generation,0,true));
    ticks+=120001;CHECK(!smart_gatt_capabilities(3,caps));smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!bluetooth_manager_powered());
    CHECK(bluetooth_manager_set_powered(true));CHECK(smart_gatt_start());
    ble_host_sim_fail(false,false,true);smart_gatt_stop();
    CHECK(smart_gatt_snapshot().state==SmartGattState::Stopping&&ble_exclusive_owner()==BleOwner::SmartLinkSetup);
    ble_host_sim_fail(false,false,false);ticks+=1001;bluetooth_manager_tick();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&bluetooth_manager_ready()&&!bluetooth_manager_exclusive_active());
    CHECK(smart_gatt_start());radio_set_mode_policy(K::Bluetooth,M::Off);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!bluetooth_manager_powered());
    radio_set_mode_policy(K::Bluetooth,M::Auto);
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    return 0;
}
