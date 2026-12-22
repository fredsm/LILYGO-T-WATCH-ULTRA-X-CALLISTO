#include "../../src/bluetooth_manager.h"
#include "../../src/ble_nimble_host.h"
#include "../../src/ble_gatt_inspector.h"
#include "../../src/ble_smart_link_gatt.h"
#include "../../src/ble_smart_link_manager.h"
#include "../../src/connectivity_manager.h"
#include "../../src/phone_relay.h"
#include "../../src/phone_http_response.h"
#include "../../src/ble_link_power.h"
#include "../../src/mouse_hid.h"
#include "hardware.hpp"
#include "../../src/radio_manager.h"
#include "../../src/memory_manager.h"
#include <WiFi.h>
#include <cstdio>
#include <cstring>
#include <thread>
#include "../../src/boot_recovery.h"

// Link only the same core manager, policy, and simulated NimBLE adapter.
static uint32_t ticks=0;
extern "C" uint32_t lv_tick_get(){return ticks;}
bool wifi_beacon_active(){return false;}
static bool internet_policy=false,wifi_connected_fixture=false;
bool network_access_enabled(){return internet_policy;}
bool network_access_external(const char*,const char*,const char*){return internet_policy;}
bool wifi_manager_connected(){return wifi_connected_fixture;}
bool wifi_manager_powered(){return wifi_connected_fixture;}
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
    // Stage 2A: stable wire contract. Legacy secure-only and current fallback
    // capability records both decode; malformed records still fail closed.
    uint8_t caps[smart_link::capability_bytes]{};
    const uint8_t expected_caps[]={1,0,12,0,1,0,0,0,0,0,0,0};
    smart_link::encode_capabilities(caps);
    CHECK(!memcmp(caps,expected_caps,sizeof(caps)));
    smart_link::Capabilities decoded{};
    CHECK(smart_link::decode_capabilities(caps,sizeof(caps),decoded));
    CHECK(!smart_link::decode_capabilities(caps,sizeof(caps)-1,decoded));
    caps[0]=2;CHECK(!smart_link::decode_capabilities(caps,sizeof(caps),decoded));caps[0]=1;
    caps[4]=3;CHECK(!smart_link::decode_capabilities(caps,sizeof(caps),decoded));caps[4]=1;
    const uint8_t fallback_caps[]={1,0,12,0,3,0,0,1,0,0,0,0};
    const uint8_t coc_caps[]={1,0,12,0,15,0,0,1,0x81,0,0,0};
    const uint8_t duplex_fallback_caps[]={1,0,12,0,11,0,0,1,0,0,0,0};
    smart_link::encode_capabilities(caps,smart_link::local_capabilities());
    CHECK(!memcmp(caps,fallback_caps,sizeof(caps))&&smart_link::decode_capabilities(caps,sizeof(caps),decoded));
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
    CHECK(smart_gatt_capabilities(12,caps)&&!memcmp(caps,coc_caps,sizeof(caps)));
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

    // 2D-F: exercise the same ATT admission, UI event queue, negotiation,
    // fragmentation and indication-confirmation path as the native service.
    using namespace smart_link;
    using W=SmartGattWrite;
    constexpr uint16_t phone=31;
    uint8_t hello_msg[value_bytes]{},select_msg[value_bytes]{},fragment[value_bytes]{};
    uint8_t client_caps[capability_bytes]{};
    const uint8_t gatt[]={uint8_t(Transport::Gatt)};
    const size_t select_len=encode_control(select_msg,Opcode::SelectTransport,2,gatt,sizeof(gatt));
    Packet output{};
    auto approve=[&](bool diagnostic=true){
        if(!smart_gatt_start(diagnostic))return false;
        smart_gatt_sim_connect(phone);smart_gatt_tick(true);
        smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
        return smart_gatt_confirm(smart_gatt_snapshot().generation,0,true);
    };
    auto subscribe_both=[&](){
        smart_gatt_sim_subscribe(phone,Channel::Control,true);
        smart_gatt_sim_subscribe(phone,Channel::Data,true);
    };
    auto make_hello=[&](uint16_t limit,bool duplex=false,bool services=false,bool gateway=false){
        auto local=local_capabilities(false,duplex,services,gateway);local.max_frame=limit;
        encode_capabilities(client_caps,local);
        return encode_control(hello_msg,Opcode::Hello,1,client_caps,sizeof(client_caps));
    };
    auto negotiate=[&](uint16_t limit,bool duplex=false,bool services=false,bool gateway=false){
        subscribe_both();const auto len=make_hello(limit,duplex,services,gateway);
        if(smart_gatt_sim_write(phone,Channel::Control,hello_msg,len)!=W::Accepted)return false;
        smart_gatt_tick(true);
        if(!smart_gatt_sim_indication(output)||output.channel!=Channel::Control||
           !decode_control(output.bytes,output.length,hdr)||hdr.opcode!=Opcode::HelloReply||hdr.request_id!=1||
           !decode_capabilities(output.bytes+control_header_bytes,hdr.payload_size,decoded)||
           decoded.max_frame!=(limit>max_frame_bytes?max_frame_bytes:limit))return false;
        if(smart_gatt_sim_write(phone,Channel::Control,select_msg,select_len)!=W::Busy)return false;
        smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
        if(smart_gatt_sim_write(phone,Channel::Control,select_msg,select_len)!=W::Accepted)return false;
        smart_gatt_tick(true);
        if(!smart_gatt_sim_indication(output)||!decode_control(output.bytes,output.length,hdr)||
           hdr.opcode!=Opcode::Status||hdr.request_id!=2||hdr.payload_size!=4||output.bytes[6]!=0||
           output.bytes[7]!=uint8_t(Transport::Gatt)||le16(output.bytes+8)!=decoded.max_frame)return false;
        smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
        return smart_gatt_snapshot().diagnostics.transport.phase==Phase::Active;
    };
    const auto hello_len=make_hello(max_frame_bytes);
    CHECK(smart_gatt_start());smart_gatt_sim_connect(phone);smart_gatt_tick(true);subscribe_both();
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::Unauthorized);
    smart_gatt_stop();CHECK(!smart_gatt_active());
    CHECK(approve());
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::NotReady);
    smart_gatt_sim_subscribe(phone,Channel::Control,true);
    smart_gatt_sim_subscribe(phone+1,Channel::Data,true);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::NotReady);
    subscribe_both();
    CHECK(smart_gatt_sim_write(phone+1,Channel::Control,hello_msg,hello_len)==W::Unauthorized);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,sizeof(fragment))==W::NotReady);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len-1)==W::Invalid);
    CHECK(negotiate(512)); // min(client maximum, local maximum)
    uint8_t fixture[max_frame_bytes]{};
    for(size_t i=0;i<sizeof(fixture);++i)fixture[i]=uint8_t(i);
    auto echo=[&](uint16_t id,uint16_t n){
        for(uint16_t offset=0;offset<n;offset+=fragment_payload_bytes){
            const auto len=encode_fragment(fragment,id,offset,n,fixture);
            if(!len||smart_gatt_sim_write(phone,Channel::Data,fragment,len)!=W::Accepted)return false;
            if(smart_gatt_sim_write(phone,Channel::Data,fragment,len)!=W::Busy)return false;
            smart_gatt_tick(true);
            if(offset+fragment_payload_bytes<n&&smart_gatt_sim_indication(output))return false;
        }
        for(uint16_t offset=0;offset<n;offset+=fragment_payload_bytes){
            const auto len=encode_fragment(fragment,id,offset,n,fixture);
            if(!smart_gatt_sim_indication(output)||output.channel!=Channel::Data||output.length!=len||
               memcmp(output.bytes,fragment,len))return false;
            // No extra indication nor input admission before confirmation.
            smart_gatt_tick(true);
            if(!smart_gatt_sim_indication(output)||memcmp(output.bytes,fragment,len)||
               smart_gatt_sim_write(phone,Channel::Data,fragment,len)!=W::Busy)return false;
            smart_gatt_sim_ack(phone,Channel::Data);smart_gatt_tick(true);
        }
        return !smart_gatt_sim_indication(output);
    };
    CHECK(echo(1,max_frame_bytes)&&echo(2,1));
    auto stats=smart_gatt_snapshot().diagnostics;
    CHECK(stats.transport.rx_frames==2&&stats.transport.tx_frames==2&&stats.transport.rx_bytes==257&&
          stats.transport.tx_bytes==257&&stats.busy_writes&&stats.rejected_writes);
    // Completed frame IDs cannot be replayed. A valid-looking but out of
    // sequence accepted write fails closed without delivering another echo.
    auto len=encode_fragment(fragment,2,0,1,fixture);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Protocol);
    CHECK(smart_gatt_snapshot().diagnostics.transport.tx_frames==2&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(approve()&&negotiate(37)&&echo(1,37));
    CHECK(smart_gatt_snapshot().diagnostics.transport.frame_limit==37);
    len=encode_fragment(fragment,2,0,38,fixture);CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    smart_gatt_tick(true);CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Protocol);
    CHECK(approve()&&negotiate(max_frame_bytes));
    len=encode_fragment(fragment,1,0,40,fixture);CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    smart_gatt_tick(true);ticks+=step_timeout_ms+1;smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TransportTimeout);
    CHECK(approve()&&negotiate(max_frame_bytes));
    len=encode_fragment(fragment,1,0,40,fixture);CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    smart_gatt_tick(true);len=encode_fragment(fragment,1,28,40,fixture);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Protocol);
    CHECK(approve());subscribe_both();
    // A secure-only peer without fallback support cannot be negotiated.
    encode_capabilities(client_caps);
    CHECK(encode_control(hello_msg,Opcode::Hello,1,client_caps,sizeof(client_caps))==hello_len);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::Accepted);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Protocol);
    CHECK(approve());subscribe_both();make_hello(max_frame_bytes);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::Accepted);smart_gatt_tick(true);
    // Stale/wrong-peer acknowledgment cannot authorize selection.
    smart_gatt_sim_ack(phone+1,Channel::Control);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().diagnostics.transport.phase==Phase::AwaitHello);
    smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
    const uint8_t coc[]={uint8_t(Transport::Coc)};
    uint8_t unsupported[value_bytes]{};
    const auto unsupported_len=encode_control(unsupported,Opcode::SelectTransport,2,coc,sizeof(coc));
    CHECK(smart_gatt_sim_write(phone,Channel::Control,unsupported,unsupported_len)==W::Accepted);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Protocol);
    CHECK(approve());subscribe_both();make_hello(max_frame_bytes);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::Accepted);smart_gatt_tick(true);
    ticks+=step_timeout_ms+1;smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TransportTimeout);
    CHECK(approve());subscribe_both();smart_gatt_sim_fail_indication(true);
    CHECK(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_len)==W::Accepted);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::IndicationFailed);smart_gatt_sim_fail_indication(false);
    CHECK(approve()&&negotiate(max_frame_bytes));
    len=encode_fragment(fragment,1,0,1,fixture);CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    smart_gatt_tick(true);smart_gatt_sim_ack(phone,Channel::Data,false);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::IndicationFailed&&smart_gatt_snapshot().diagnostics.transport.tx_frames==0);
    CHECK(approve()&&negotiate(max_frame_bytes));
    smart_gatt_sim_subscribe(phone,Channel::Data,false);
    CHECK(!smart_gatt_capabilities(phone,caps));smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::SubscriptionLost);
    CHECK(approve()&&negotiate(max_frame_bytes));
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);smart_gatt_tick(true);
    smart_gatt_sim_disconnect();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_gatt_sim_indication(output)&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(approve()&&negotiate(max_frame_bytes));
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    radio_set_mode_policy(K::Bluetooth,M::Off);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Unauthorized);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_gatt_sim_indication(output)&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    radio_set_mode_policy(K::Bluetooth,M::Auto);

    // Stage 3A-C: GATT negotiates a single secure CoC on the *same* handle.
    // The host confirmation, not the UI tick or a write response, gates open.
    auto select_coc=[&](uint16_t limit,bool duplex=false,bool services=false,bool gateway=false){
        subscribe_both();auto cap=local_capabilities(true,duplex,services,gateway);cap.max_frame=limit;
        encode_capabilities(client_caps,cap);
        const auto hello_n=encode_control(hello_msg,Opcode::Hello,1,client_caps,sizeof(client_caps));
        if(smart_gatt_sim_write(phone,Channel::Control,hello_msg,hello_n)!=W::Accepted)return false;
        smart_gatt_tick(true);
        if(!smart_gatt_sim_indication(output)||!decode_control(output.bytes,output.length,hdr)||
           !decode_capabilities(output.bytes+control_header_bytes,hdr.payload_size,decoded)||
           decoded.psm!=coc_psm||!(decoded.features&L2capCoc))return false;
        smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
        if(smart_gatt_sim_write(phone,Channel::Control,unsupported,unsupported_len)!=W::Accepted)return false;
        smart_gatt_tick(true);
        return smart_gatt_sim_indication(output)&&decode_control(output.bytes,output.length,hdr)&&
               hdr.opcode==Opcode::Status&&output.bytes[7]==uint8_t(Transport::Coc)&&
               le16(output.bytes+8)==limit;
    };
    auto open_coc=[&](uint16_t limit,uint16_t mtu=coc_mtu,bool duplex=false,bool diagnostic=true){
        if(!approve(diagnostic)||!select_coc(limit,duplex))return false;
        smart_gatt_sim_ack(phone,Channel::Control);
        // Socket might arrive before the UI sees the indication confirmation.
        if(!smart_coc_sim_connect(phone,mtu))return false;
        smart_gatt_tick(true);return smart_gatt_snapshot().diagnostics.transport.phase==Phase::CocActive;
    };
    CHECK(smart_gatt_start());smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    CHECK(!smart_coc_sim_connect(phone));smart_gatt_stop();
    CHECK(approve());CHECK(!smart_coc_sim_connect(phone));
    CHECK(select_coc(max_frame_bytes));CHECK(!smart_coc_sim_connect(phone));
    smart_gatt_sim_ack(phone,Channel::Control);
    CHECK(!smart_coc_sim_connect(phone+1)&&!smart_coc_sim_connect(phone,23));
    CHECK(smart_coc_sim_connect(phone,64)&&!smart_coc_sim_connect(phone));smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().diagnostics.transport.phase==Phase::CocActive);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::NotReady);
    uint8_t record[coc_header_bytes+max_frame_bytes]{},returned[sizeof(record)]{};
    auto make_record=[&](uint16_t id,uint16_t length){put16(record,id);put16(record+2,length);memcpy(record+4,fixture,length);};
    size_t result_len=0;
    make_record(1,max_frame_bytes);
    CHECK(smart_coc_sim_receive(phone,record,2)); // split stream header
    CHECK(smart_coc_sim_receive(phone,record+2,coc_mtu));
    CHECK(!smart_coc_sim_take_tx(returned,sizeof(returned),result_len));
    smart_coc_sim_credit(false);
    CHECK(smart_coc_sim_receive(phone,record+2+coc_mtu,sizeof(record)-2-coc_mtu));
    CHECK(!smart_coc_sim_take_tx(returned,sizeof(returned),result_len));
    CHECK(!smart_coc_sim_receive(phone,record,1)); // unread complete record holds its credit
    smart_gatt_tick(true); // UI echo queues TX through the generic slots
    CHECK(smart_coc_stats().stalls==1&&smart_coc_stats().tx_frames==0);
    smart_coc_sim_credit(true);
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==sizeof(record)&&!memcmp(record,returned,result_len));
    CHECK(smart_coc_stats().rx_frames==1&&smart_coc_stats().tx_frames==1&&smart_coc_stats().tx_bytes==max_frame_bytes);
    make_record(2,1);CHECK(smart_coc_sim_receive(phone,record,5));smart_gatt_tick(true);
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==5&&!memcmp(record,returned,5));
    CHECK(!smart_coc_sim_receive(phone,record,5));smart_gatt_tick(true); // duplicate ID
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::CocFailed&&
          smart_gatt_snapshot().diagnostics.coc.fault==CocFault::Protocol&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    // Unopened CoC only: allow a fresh explicit GATT selection on same link.
    CHECK(approve()&&select_coc(max_frame_bytes));smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
    ticks+=coc_open_ms+1;smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().diagnostics.transport.phase==Phase::AwaitSelection&&!smart_coc_sim_connect(phone));
    const auto fallback_len=encode_control(select_msg,Opcode::SelectTransport,3,gatt,sizeof(gatt));
    CHECK(smart_gatt_sim_write(phone,Channel::Control,select_msg,fallback_len)==W::Accepted);smart_gatt_tick(true);
    smart_gatt_sim_ack(phone,Channel::Control);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().diagnostics.transport.phase==Phase::Active&&echo(1,37));smart_gatt_stop();
    encode_control(select_msg,Opcode::SelectTransport,2,gatt,sizeof(gatt));
    // CoC admission/allocation failure leaves GATT fully operational.
    smart_coc_sim_fail_register(true);CHECK(approve());
    CHECK(smart_gatt_capabilities(phone,caps)&&!memcmp(caps,duplex_fallback_caps,sizeof(caps))&&negotiate(37)&&echo(1,37));
    smart_gatt_stop();smart_coc_sim_fail_register(false);
    CHECK(open_coc(37));make_record(1,38);
    CHECK(!smart_coc_sim_receive(phone,record,42));smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().diagnostics.coc.fault==CocFault::Protocol);
    CHECK(open_coc(37));make_record(1,37);CHECK(smart_coc_sim_receive(phone,record,3));
    ticks+=step_timeout_ms+1;smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TransportTimeout);
    CHECK(open_coc(37));make_record(1,37);smart_coc_sim_credit(false);CHECK(smart_coc_sim_receive(phone,record,41));smart_gatt_tick(true);
    ticks+=step_timeout_ms+1;smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TransportTimeout&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(open_coc(37));make_record(1,37);smart_coc_sim_fail_send(true);
    CHECK(smart_coc_sim_receive(phone,record,41));smart_gatt_tick(true);smart_coc_sim_fail_send(false);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().diagnostics.coc.fault==CocFault::Send);
    CHECK(open_coc(37));smart_coc_sim_disconnect();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::CocFailed);
    CHECK(open_coc(37));smart_gatt_sim_subscribe(phone,Channel::Data,false);
    CHECK(!smart_coc_sim_receive(phone,record,41));smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::SubscriptionLost);
    CHECK(open_coc(37));smart_coc_sim_credit(false);CHECK(smart_coc_sim_receive(phone,record,41));smart_gatt_tick(true);
    radio_set_mode_policy(K::Bluetooth,M::Off);smart_coc_sim_credit(true);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    radio_set_mode_policy(K::Bluetooth,M::Auto);
    // Stage 3D-F: modern service-mode transport, independent IDs and RX/TX
    // ownership. A blocked outgoing indication cannot release queued input.
    using Io=SmartLinkIo;
    CHECK(approve(false)&&negotiate(37,true));
    auto link_token=smart_gatt_snapshot().generation;
    CHECK((smart_gatt_snapshot().diagnostics.transport.features&DuplexRecords)!=0);
    Frame inbound{};
    CHECK(smart_link_send(link_token-1,fixture,1)==Io::NotReady);
    CHECK(smart_link_receive(link_token,inbound)==Io::WouldBlock);
    CHECK(smart_link_send(link_token,fixture,0)==Io::Invalid);
    CHECK(smart_link_send(link_token,fixture,38)==Io::Invalid);
    CHECK(smart_link_send(link_token,fixture,37)==Io::Accepted);
    CHECK(smart_link_send(link_token,fixture,1)==Io::WouldBlock);
    smart_gatt_tick(true);CHECK(smart_gatt_sim_indication(output));
    CHECK(le16(output.bytes)==1&&le16(output.bytes+2)==0);
    len=encode_fragment(fragment,99,0,15,fixture);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);
    smart_gatt_sim_ack(phone,Channel::Data);smart_gatt_tick(true);
    len=encode_fragment(fragment,99,14,15,fixture);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Accepted);smart_gatt_tick(true);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Busy);
    smart_gatt_sim_ack(phone,Channel::Data);smart_gatt_tick(true);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,fragment,len)==W::Busy);
    CHECK(smart_link_receive(link_token,inbound)==Io::Accepted&&inbound.id==99&&inbound.length==15&&!memcmp(inbound.bytes,fixture,15));
    CHECK(smart_link_receive(link_token,inbound)==Io::WouldBlock);
    smart_gatt_sim_ack(phone,Channel::Data);smart_gatt_tick(true);
    CHECK(smart_link_send(link_token,fixture,1)==Io::Accepted);smart_gatt_tick(true);
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==2);
    smart_gatt_stop();CHECK(smart_link_send(link_token,fixture,1)==Io::NotReady);

    CHECK(open_coc(256,64,true,false));link_token=smart_gatt_snapshot().generation;
    smart_coc_sim_credit(false);
    CHECK(smart_link_send(link_token,fixture,256)==Io::Accepted);
    CHECK(smart_link_send(link_token,fixture,1)==Io::WouldBlock);
    // Incoming records are independent of a stalled TX. Two records may
    // share one SDU; the second waits in the bounded tail for UI consumption.
    make_record(89,3);put16(record+7,90);put16(record+9,2);record[11]=0x42;record[12]=0x43;
    CHECK(smart_coc_sim_receive(phone,record,2));
    CHECK(smart_coc_sim_receive(phone,record+2,11));
    CHECK(!smart_coc_sim_receive(phone,record,1));
    CHECK(smart_link_receive(link_token,inbound)==Io::Accepted&&inbound.id==89&&inbound.length==3&&!memcmp(inbound.bytes,fixture,3));
    CHECK(!smart_coc_sim_receive(phone,record,1));
    CHECK(smart_link_receive(link_token,inbound)==Io::Accepted&&inbound.id==90&&inbound.length==2&&inbound.bytes[0]==0x42&&inbound.bytes[1]==0x43);
    CHECK(smart_link_receive(link_token,inbound)==Io::WouldBlock);
    CHECK(smart_coc_stats().rx_frames==2&&smart_coc_stats().stalls==1&&smart_coc_stats().tx_frames==0);
    smart_coc_sim_credit(true);
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==sizeof(returned)&&
          le16(returned)==1&&le16(returned+2)==256&&!memcmp(returned+4,fixture,256));
    CHECK(smart_link_send(link_token,fixture,1)==Io::Accepted);
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==5&&le16(returned)==2);
    smart_gatt_stop();CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(open_coc(37,64,true,false));CHECK(smart_link_receive(link_token,inbound)==Io::NotReady);smart_gatt_stop();
    // Host work event is tied to the old native port, not a restored manual
    // ON host. A fresh setup must always be able to register its work slot.
    CHECK(bluetooth_manager_set_powered(true));CHECK(open_coc(37,64,true,false));
    smart_gatt_stop();CHECK(bluetooth_manager_powered()&&ble_host_ready());
    CHECK(open_coc(37,64,true,false));smart_gatt_stop();CHECK(bluetooth_manager_set_powered(false));
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    CHECK(open_coc(37));ble_host_sim_fail(false,false,true);smart_gatt_stop();
    CHECK(smart_gatt_snapshot().state==SmartGattState::Stopping&&tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    ble_host_sim_fail(false,false,false);ticks+=1001;bluetooth_manager_tick();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    // Stage 4A-C: persistent application trust never comes from a mere bond
    // or a Stage 3 diagnostic. Enrollment needs a separate local confirmation.
    using Trust=SmartLinkTrust;
    CHECK(smart_link_manager_trust()==Trust::Empty&&!smart_link_manager_connect());
    CHECK(approve());CHECK(smart_link_manager_trust()==Trust::Empty);smart_gatt_stop();
    smart_gatt_sim_bond(42,7);
    CHECK(smart_link_manager_enroll()&&!smart_coc_available());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_compare(123456);smart_gatt_tick(true);
    const auto enroll_gen=smart_gatt_snapshot().generation;
    CHECK(smart_gatt_confirm(enroll_gen,123456,true));
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().state==SmartGattState::TrustApproval);
    CHECK(!smart_gatt_capabilities(phone,caps)&&smart_link_manager_trust()==Trust::Empty);
    CHECK(!smart_gatt_confirm(enroll_gen-1,0,true));
    CHECK(!smart_gatt_confirm(enroll_gen,123456,true));
    CHECK(smart_gatt_confirm(enroll_gen,0,true));
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustSaved);
    CHECK(smart_link_manager_trust()==Trust::Trusted&&!smart_link_manager_enroll());
    CHECK(!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    // Same bonded identity on a fresh ACL handle, without numeric comparison.
    CHECK(smart_link_manager_connect());smart_gatt_sim_connect(phone+1);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().state==SmartGattState::Securing&&!smart_gatt_capabilities(phone+1,caps));
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_snapshot().state==SmartGattState::Ready&&smart_gatt_capabilities(phone+1,caps));
    // A duplicate initial encryption event may be queued after fast restored
    // security. Reverify trust without extending the local test deadline.
    const auto before_duplicate=smart_gatt_snapshot().remaining_ms;
    ticks+=1000;smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_capabilities(phone+1,caps)&&smart_gatt_snapshot().remaining_ms==before_duplicate-1000);
    smart_gatt_sim_disconnect();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_link_manager_trust()==Trust::Trusted);
    CHECK(!smart_gatt_confirm(enroll_gen,0,true));
    // Both modern transports use the trusted session with the same Stage 3
    // framing; explicitly confirm status and allow CoC only on the live ACL.
    CHECK(smart_link_manager_connect());smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(negotiate(37,true));
    CHECK(smart_link_send(smart_gatt_snapshot().generation,fixture,1)==Io::Accepted);
    smart_gatt_tick(true);CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==1);
    // Security changes after transport negotiation fail closed.
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Security);
    CHECK(smart_link_manager_connect());smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(select_coc(37,true));smart_gatt_sim_ack(phone,Channel::Control);
    CHECK(smart_coc_sim_connect(phone));smart_gatt_tick(true);
    make_record(9,1);CHECK(smart_coc_sim_receive(phone,record,5));smart_gatt_tick(true);
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==5&&le16(returned)==1&&returned[4]==fixture[0]);
    smart_gatt_tick(false);CHECK(!smart_gatt_active()&&smart_link_manager_trust()==Trust::Trusted);

    // A different identity, replaced key, unknown bond or security downgrade
    // cannot restore application trust; the original enrollment remains.
    smart_gatt_sim_bond(43,7);CHECK(smart_link_manager_connect());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustMismatch);
    smart_gatt_sim_bond(42,8);CHECK(smart_link_manager_connect());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustMismatch);
    smart_gatt_sim_bond(42,7,false);CHECK(smart_link_manager_connect());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustMismatch);
    smart_gatt_sim_bond(42,7);CHECK(smart_link_manager_connect());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_bond(42,8);smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustMismatch);
    smart_gatt_sim_bond(42,7);CHECK(smart_link_manager_connect());
    smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,false);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::Security);
    CHECK(smart_link_manager_connect());smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_compare(111111);smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&smart_gatt_snapshot().end==SmartGattEnd::TrustMismatch);
    CHECK(smart_link_manager_trust()==Trust::Trusted);
    // Revocation during a valid session revokes capability access first,
    // even if native teardown and the flash write fail.
    CHECK(smart_link_manager_connect());smart_gatt_sim_connect(phone);smart_gatt_tick(true);
    smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
    CHECK(smart_gatt_capabilities(phone,caps));
    ble_host_sim_fail(false,false,true);smart_link_manager_sim_fail_storage(false,true);
    CHECK(!smart_link_manager_forget()&&!smart_gatt_capabilities(phone,caps));
    CHECK(smart_link_manager_trust()==Trust::Unavailable&&!smart_link_manager_connect());
    ble_host_sim_fail(false,false,false);ticks+=1001;bluetooth_manager_tick();smart_gatt_tick(true);
    CHECK(!smart_gatt_active()&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    smart_link_manager_sim_fail_storage(false,false);
    CHECK(smart_link_manager_forget()&&smart_link_manager_trust()==Trust::Empty&&!smart_link_manager_connect());

    // Existing SC bond enrollment is also explicitly approved. Decline,
    // stale/cancelled transactions, storage errors and malformed records do
    // not silently create or replace a trust grant.
    auto enrollment_prompt=[&](){
        if(!smart_link_manager_enroll())return false;
        smart_gatt_sim_connect(phone);smart_gatt_tick(true);
        smart_gatt_sim_security(true,true,true);smart_gatt_tick(true);
        return smart_gatt_snapshot().state==SmartGattState::TrustApproval;
    };
    CHECK(enrollment_prompt()&&smart_gatt_confirm(smart_gatt_snapshot().generation,0,false));
    CHECK(smart_link_manager_trust()==Trust::Empty);
    CHECK(enrollment_prompt());smart_gatt_tick(false);CHECK(smart_link_manager_trust()==Trust::Empty);
    CHECK(enrollment_prompt());smart_link_manager_sim_fail_storage(false,true);
    CHECK(!smart_gatt_confirm(smart_gatt_snapshot().generation,0,true));
    CHECK(smart_gatt_snapshot().end==SmartGattEnd::TrustStorage&&smart_link_manager_trust()==Trust::Unavailable);
    smart_link_manager_sim_fail_storage(false,false);CHECK(smart_link_manager_forget());
    smart_link_manager_sim_fail_storage(true,false);
    CHECK(smart_link_manager_trust()==Trust::Unavailable&&!smart_link_manager_enroll()&&!smart_link_manager_connect());
    smart_link_manager_sim_fail_storage(false,false);
    smart_link_manager_sim_corrupt();
    CHECK(smart_link_manager_trust()==Trust::Unavailable&&!smart_link_manager_enroll()&&!smart_link_manager_connect());
    CHECK(smart_link_manager_forget()&&smart_link_manager_trust()==Trust::Empty);
    CHECK(enrollment_prompt());CHECK(smart_gatt_confirm(smart_gatt_snapshot().generation,0,true));
    CHECK(smart_link_manager_trust()==Trust::Trusted);
    radio_set_mode_policy(K::Bluetooth,M::Off);CHECK(!smart_link_manager_connect());
    radio_set_mode_policy(K::Bluetooth,M::Auto);
    CHECK(ble_scan_add(first));CHECK(!smart_link_manager_connect()&&ble_scan_active());ble_scan_remove(first);
    // Stage 4D-F: opt-in, background lease, service readiness, reconnect,
    // Smart Power, competing scanner and exclusive owner arbitration.
    using LinkState=SmartLinkState;
    auto manager_tick=[](){smart_link_manager_tick(false,false);};
    CHECK(!smart_link_manager_enabled());manager_tick();CHECK(!smart_gatt_active());
    CHECK(smart_link_manager_set_enabled(true)&&smart_link_manager_enabled());
    CHECK(smart_link_manager_set_enabled(false));smart_link_manager_sim_reload();
    CHECK(!smart_link_manager_enabled());
    CHECK(smart_link_manager_set_enabled(true));smart_link_manager_sim_reload();
    CHECK(smart_link_manager_trust()==Trust::Trusted&&smart_link_manager_enabled());
    boot_recovery_flag()=true;manager_tick();CHECK(!smart_gatt_active());
    CHECK(smart_link_manager_set_enabled(true));boot_recovery_flag()=false;
    radio_set_mode_policy(K::Wifi,M::On);manager_tick();CHECK(!smart_gatt_active());
    radio_set_mode_policy(K::Wifi,M::Auto);manager_tick();
    CHECK(smart_gatt_persistent()&&ble_smart_link_owned()&&!bluetooth_manager_exclusive_active());
    CHECK(!smart_link_manager_session()&&smart_link_manager_status().state==LinkState::Advertising);
    smart_gatt_sim_connect(phone);manager_tick();smart_gatt_sim_security(true,true,true);manager_tick();
    CHECK(smart_gatt_capabilities(phone,caps)&&decode_capabilities(caps,sizeof(caps),decoded)&&(decoded.features&ServiceSessions));
    CHECK(negotiate(64,true,true));
    CHECK(!smart_link_manager_session());manager_tick();manager_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==1&&le16(output.bytes+4)==sizeof(session_probe)&&
          !memcmp(output.bytes+fragment_header_bytes,session_probe,sizeof(session_probe)));
    smart_gatt_sim_ack(phone,Channel::Data);manager_tick();
    uint8_t probe_reply[value_bytes]{};
    auto pn=encode_fragment(probe_reply,1,0,sizeof(session_reply),session_reply);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,probe_reply,pn)==W::Accepted);manager_tick();
    const auto session=smart_link_manager_session();
    CHECK(session&&smart_link_manager_status().state==LinkState::Online&&ble_link_active());
    CHECK(!smart_link_manager_can_send(session-1));
    CHECK(smart_link_manager_send(session,fixture,1));manager_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==2);
    smart_gatt_sim_ack(phone,Channel::Data);manager_tick();manager_tick();
    ticks+=6000;manager_tick();ble_link_tick(ticks,true);
    CHECK(ble_link_stats().requested==BleInterval::Saving);
    ticks+=130000;manager_tick();CHECK(smart_link_manager_session()==session);
    CHECK(ble_scan_add(first)&&ble_scan_confirmed()&&smart_link_manager_session()==session);
    {RadioTransition lock;CHECK(lock&&!radio_action_allowed(RadioAction::WifiUp,false,true));}
    manager_tick();CHECK(smart_link_manager_session()==session); // scan claim is never evicted
    smart_gatt_sim_disconnect();manager_tick();
    CHECK(!smart_gatt_active()&&!ble_link_active()&&!smart_link_manager_session()&&ble_scan_active()&&ble_scan_confirmed());
    CHECK(!smart_link_manager_send(session,fixture,1));manager_tick();CHECK(!smart_gatt_active());
    ticks+=2001;manager_tick();CHECK(smart_gatt_persistent()&&ble_scan_active()&&ble_scan_confirmed());
    ble_scan_remove(first);
    CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);manager_tick();smart_gatt_sim_security(true,true,true);manager_tick();
    CHECK(select_coc(64,true,true));smart_gatt_sim_ack(phone,Channel::Control);
    CHECK(smart_coc_sim_connect(phone));manager_tick();manager_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==8&&le16(returned)==1&&
          !memcmp(returned+4,session_probe,sizeof(session_probe)));
    const uint8_t coc_reply[]={1,0,4,0,1,2,1,0};
    CHECK(smart_coc_sim_receive(phone,coc_reply,sizeof(coc_reply)));manager_tick();
    CHECK(smart_link_manager_session()&&smart_link_manager_session()!=session&&smart_link_manager_status().transport==Transport::Coc);
    CHECK(smart_link_manager_status().reconnects==1);
    CHECK(ble_exclusive_acquire(BleOwner::Mouse)&&!smart_gatt_active()&&smart_link_manager_enabled());
    CHECK(ble_exclusive_release(BleOwner::Mouse));manager_tick();CHECK(!smart_gatt_active());
    ticks+=20001;manager_tick();CHECK(smart_gatt_persistent());
    CHECK(ble_scan_add(first)&&ble_scan_promote(first,BleOwner::GattExplorer));
    CHECK(!smart_gatt_active()&&!ble_scan_active()&&ble_exclusive_owner()==BleOwner::GattExplorer);
    CHECK(ble_exclusive_release(BleOwner::GattExplorer));ticks+=20001;manager_tick();CHECK(smart_gatt_persistent());
    // A legitimate WiFi request can yield the sole persistent claim. Worker
    // admission cannot manipulate UI-owned GATT; the UI later honors its flag.
    bool worker_allowed=true;
    std::thread worker([&](){RadioTransition lock;worker_allowed=lock&&radio_action_allowed(RadioAction::WifiUp,false,true);});
    worker.join();CHECK(!worker_allowed&&smart_gatt_persistent());
    manager_tick();CHECK(!smart_gatt_active()&&smart_link_manager_enabled());
    ticks+=20001;manager_tick();CHECK(smart_gatt_persistent());
    {RadioTransition lock;CHECK(lock&&radio_action_allowed(RadioAction::WifiUp,false,true));}
    CHECK(!smart_gatt_active()&&smart_link_manager_enabled());
    ticks+=20001;manager_tick();CHECK(smart_gatt_persistent());
    radio_set_mode_policy(K::Bluetooth,M::Off);manager_tick();CHECK(!smart_gatt_active()&&smart_link_manager_enabled());
    radio_set_mode_policy(K::Bluetooth,M::Auto);ticks+=20001;manager_tick();CHECK(smart_gatt_persistent());
    // Mismatched peers do not reset backoff; a new attempt never inherits data.
    smart_gatt_sim_bond(1234,7);smart_gatt_sim_connect(phone);manager_tick();CHECK(!smart_gatt_active());
    CHECK(smart_link_manager_status().retry_ms>0);
    smart_gatt_sim_bond(42,7);ticks+=60001;manager_tick();CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);manager_tick();smart_gatt_sim_security(true,true,true);manager_tick();
    CHECK(!negotiate(64,true,false)&&!smart_gatt_active()&&!smart_link_manager_session());manager_tick();
    ticks+=60001;manager_tick();CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);manager_tick();smart_gatt_sim_security(true,true,true);manager_tick();
    CHECK(negotiate(64,true,true));manager_tick();manager_tick();
    CHECK(smart_gatt_sim_indication(output));smart_gatt_sim_ack(phone,Channel::Data);manager_tick();
    const uint8_t bad_reply[]={1,2,9,0};pn=encode_fragment(probe_reply,1,0,sizeof(bad_reply),bad_reply);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,probe_reply,pn)==W::Accepted);manager_tick();
    CHECK(!smart_gatt_active()&&!smart_link_manager_session());
    ticks+=60001;manager_tick();CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);manager_tick();smart_gatt_sim_security(true,true,true);manager_tick();
    CHECK(negotiate(64,true,true));manager_tick();ticks+=10001;manager_tick();
    CHECK(!smart_gatt_active()&&!smart_link_manager_session());
    ticks+=60001;manager_tick();CHECK(smart_gatt_persistent());
    ble_host_sim_fail(false,false,true);smart_link_manager_sim_fail_storage(false,true);
    CHECK(!smart_link_manager_set_enabled(false)&&!smart_link_manager_enabled()&&ble_smart_link_owned());
    CHECK(!smart_link_manager_session());ble_host_sim_fail(false,false,false);
    ticks+=1001;manager_tick();CHECK(!smart_gatt_active()&&!ble_smart_link_owned());
    smart_link_manager_sim_fail_storage(false,false);
    CHECK(smart_link_manager_forget()&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);

    // Stage 5A-C: pure root selection, explicit phone capability exchange,
    // strict request lifecycle, and real stage-4 transport integration.
    using Gateway=ConnectivityGateway;using Scope=ConnectivityScope;using Ready=ConnectivityReadiness;
    using PGKind=phone_gateway::Kind;using PGState=phone_gateway::State;
    ConnectivityInputs inputs{};
    inputs.wifi_allowed=inputs.wifi_connected=true;
    CHECK(connectivity_select(Scope::Internet,inputs).readiness==Ready::InternetDisabled);
    CHECK(connectivity_select(Scope::LocalNetwork,inputs).gateway==Gateway::Wifi);
    inputs.internet=true;CHECK(connectivity_select(Scope::Internet,inputs).usable());
    inputs.suspended=true;CHECK(!connectivity_select(Scope::Internet,inputs).usable());inputs.suspended=false;
    inputs.busy=true;CHECK(connectivity_select(Scope::Internet,inputs).readiness==Ready::Busy);inputs.busy=false;
    inputs.wifi_allowed=false;inputs.ble_allowed=inputs.phone_enabled=true;
    CHECK(connectivity_select(Scope::Internet,inputs).readiness==Ready::WaitingForPhone);
    inputs.phone_generation=7;inputs.phone_frame_limit=64;inputs.phone_fresh=true;inputs.phone_state=PGState::Ready;
    inputs.phone={phone_gateway::TcpRelay,uint8_t(phone_gateway::Present|phone_gateway::Internet|phone_gateway::Validated|phone_gateway::Cellular)};
    auto candidate=connectivity_select(Scope::Internet,inputs);
    CHECK(candidate.gateway==Gateway::BlePhone&&candidate.readiness==Ready::Ready&&candidate.usable());
    CHECK(connectivity_select(Scope::LocalNetwork,inputs).gateway==Gateway::None);
    inputs.wifi_allowed=true;CHECK(connectivity_select(Scope::Internet,inputs).gateway==Gateway::Wifi);
    inputs.wifi_connected=false;inputs.internet=false;CHECK(connectivity_select(Scope::Internet,inputs).readiness==Ready::InternetDisabled);
    // Record codec and pure request state machine. Service offers are not
    // permission grants and no event may widen a previously reported set.
    phone_gateway::SnapshotExchange exchange;
    uint8_t msg[max_frame_bytes]{},body[]={0,0,0,uint8_t(phone_gateway::Present|phone_gateway::Internet|phone_gateway::Validated|phone_gateway::Cellular)};
    auto pack=[&](PGKind kind,uint16_t id,const uint8_t* bytes,size_t len){
        return phone_gateway::encode(msg,sizeof(msg),kind,phone_gateway::control_service,phone_gateway::snapshot_operation,id,bytes,len);
    };
    phone_gateway::Header ph{};
    exchange.begin(1,true,UINT32_MAX-500);
    CHECK(exchange.state()==PGState::Queued&&exchange.request(msg,sizeof(msg))==8&&phone_gateway::decode(msg,8,ph)&&ph.id==2);
    CHECK(!exchange.refresh(0)&&!phone_gateway::decode(msg,7,ph));
    exchange.sent();exchange.tick(10000);CHECK(exchange.state()==PGState::TimedOut&&!exchange.fresh(10000));
    auto n=pack(PGKind::Reply,2,body,sizeof(body));exchange.receive(msg,n,10001);CHECK(exchange.state()==PGState::TimedOut);
    CHECK(exchange.refresh(10002)&&exchange.request(msg,sizeof(msg))==8&&phone_gateway::decode(msg,8,ph)&&ph.id==3);
    exchange.sent();n=pack(PGKind::Reply,2,body,sizeof(body));exchange.receive(msg,n,10003);CHECK(exchange.state()==PGState::Awaiting);
    n=pack(PGKind::Reply,3,body,sizeof(body));exchange.receive(msg,n,10004);CHECK(exchange.fresh(10004));
    CHECK(!exchange.fresh(10004+phone_gateway::status_fresh_ms));
    body[1]=phone_gateway::TcpRelay;n=pack(PGKind::Update,0,body,sizeof(body));exchange.receive(msg,n,10005);CHECK(exchange.state()==PGState::ProtocolError);
    exchange.begin(2,true,0);exchange.sent();body[1]=0;body[3]=phone_gateway::Validated;
    n=pack(PGKind::Reply,2,body,sizeof(body));exchange.receive(msg,n,1);CHECK(exchange.state()==PGState::ProtocolError);
    exchange.begin(3,true,0);exchange.sent();uint8_t denied[]={uint8_t(phone_gateway::Result::Denied)};
    n=pack(PGKind::Reply,2,denied,sizeof(denied));exchange.receive(msg,n,1);CHECK(exchange.state()==PGState::Denied);
    exchange.begin(4,false,0);CHECK(!exchange.request(msg,sizeof(msg))&&!exchange.refresh(1));
    exchange.begin(5,true,0);body[3]=phone_gateway::Present;
    n=pack(PGKind::Update,0,body,sizeof(body));exchange.receive(msg,n,1);
    CHECK(exchange.state()==PGState::Queued&&!exchange.fresh(1));
    exchange.tick(phone_gateway::request_timeout_ms);
    CHECK(exchange.state()==PGState::TimedOut&&!exchange.request(msg,sizeof(msg)));
    // Stage 5D: one stream, bounded open/write/read/close and correlated replies.
    using Op=phone_relay::Op;phone_relay::Exchange relay;
    CHECK(phone_relay::public_host("api.open-meteo.com")&&!phone_relay::public_host("127.0.0.1")&&
        !phone_relay::public_host("router.local")&&!phone_relay::public_host("bad@site.com"));
    auto relay_token=relay.reserve(5,64);CHECK(relay_token&&!relay.reserve(5,64));
    const uint8_t hostname[]={'a','.','i','o'};
    CHECK(!relay.submit(relay_token,Op::Write,hostname,sizeof(hostname),0));
    CHECK(relay.submit(relay_token,Op::Open,hostname,sizeof(hostname),0));
    auto relay_reply=[&](Op op,uint16_t id,const uint8_t* b,size_t count){
        return phone_gateway::encode(msg,sizeof(msg),PGKind::Reply,phone_relay::service,uint8_t(op),id,b,count);
    };
    uint8_t ok[]={0},reply_bytes[64]{};
    n=relay.request(msg,sizeof(msg));CHECK(n==12&&msg[2]==phone_relay::service);
    relay.sent(2);n=relay_reply(Op::Open,2,ok,1);relay.receive(msg,n);
    CHECK(relay.take(relay_token,reply_bytes,sizeof(reply_bytes))==1&&relay.opened);
    CHECK(relay.submit(relay_token,Op::Write,hostname,4,1));relay.sent(3);
    n=relay_reply(Op::Write,2,ok,1);relay.receive(msg,n);CHECK(!relay.take(relay_token,reply_bytes,sizeof(reply_bytes)));
    n=relay_reply(Op::Write,3,ok,1);relay.receive(msg,n);CHECK(relay.take(relay_token,reply_bytes,sizeof(reply_bytes))==1);
    uint8_t read_size[]={2,0};CHECK(relay.submit(relay_token,Op::Read,read_size,2,2));relay.sent(4);
    uint8_t data_reply[]={0,33,44};n=relay_reply(Op::Read,4,data_reply,3);relay.receive(msg,n);
    CHECK(relay.take(relay_token,reply_bytes,sizeof(reply_bytes))==3&&reply_bytes[2]==44);
    CHECK(relay.submit(relay_token,Op::Close,nullptr,0,3));relay.sent(5);
    n=relay_reply(Op::Close,5,ok,1);relay.receive(msg,n);CHECK(relay.take(relay_token,reply_bytes,sizeof(reply_bytes))==1&&!relay.opened);
    relay.release(relay_token);auto relay_token2=relay.reserve(5,64);CHECK(relay_token2&&relay_token2!=relay_token&&relay.id==5);
    CHECK(relay.submit(relay_token2,Op::Open,hostname,4,10));relay.tick(10+phone_gateway::request_timeout_ms);
    CHECK(relay.take(relay_token2,reply_bytes,sizeof(reply_bytes))==-1);
    relay.reset(6,64);CHECK(!relay.token&&relay.id==1);
    // Strict HTTP response handling including chunked, length and truncation.
    auto parse_http=[](const char* response,int ending,char* out,size_t cap,int& status){
        size_t pos=0,size=strlen(response);
        return phone_http_response([&]()->int{return pos<size?(unsigned char)response[pos++]:ending;},out,cap,status);
    };
    char http[32];int status_code=0;
    CHECK(parse_http("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc",-1,http,sizeof(http),status_code)==PhoneHttpsResult::Ok&&strcmp(http,"abc")==0);
    CHECK(parse_http("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nab\r\n1\r\nc\r\n0\r\n\r\n",-1,http,sizeof(http),status_code)==PhoneHttpsResult::Ok);
    CHECK(parse_http("HTTP/1.0 200 OK\r\n\r\nabc",-1,http,sizeof(http),status_code)==PhoneHttpsResult::Invalid);
    CHECK(parse_http("HTTP/1.0 200 OK\r\n\r\nabc",-2,http,sizeof(http),status_code)==PhoneHttpsResult::Ok);
    CHECK(parse_http("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabc",-1,http,sizeof(http),status_code)==PhoneHttpsResult::Invalid);
    CHECK(parse_http("HTTP/1.1 302 Found\r\n\r\n",-1,http,sizeof(http),status_code)==PhoneHttpsResult::Http&&status_code==302);
    // The feature cannot be requested independently of the trusted duplex session.
    auto invalid_cap=local_capabilities();invalid_cap.features|=GatewayServices;
    encode_capabilities(client_caps,invalid_cap);CHECK(!decode_capabilities(client_caps,sizeof(client_caps),decoded));

    CHECK(enrollment_prompt()&&smart_gatt_confirm(smart_gatt_snapshot().generation,0,true));
    CHECK(smart_link_manager_set_enabled(true));
    auto gateway_tick=[&](){manager_tick();connectivity_manager_tick();};
    CHECK(connectivity_manager_status().internet.readiness==Ready::InternetDisabled);
    internet_policy=true;
    gateway_tick();CHECK(smart_gatt_persistent()&&connectivity_manager_status().internet.readiness==Ready::WaitingForPhone);
    smart_gatt_sim_connect(phone);gateway_tick();smart_gatt_sim_security(true,true,true);gateway_tick();
    CHECK(negotiate(64,true,true,true));
    gateway_tick();gateway_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==1);smart_gatt_sim_ack(phone,Channel::Data);gateway_tick();
    pn=encode_fragment(probe_reply,1,0,sizeof(session_reply),session_reply);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,probe_reply,pn)==W::Accepted);gateway_tick();gateway_tick();
    CHECK(smart_link_manager_session()&&(smart_link_manager_status().features&GatewayServices));
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==2&&
        phone_gateway::decode(output.bytes+fragment_header_bytes,output.length-fragment_header_bytes,ph)&&ph.id==2&&ph.kind==PGKind::Request);
    smart_gatt_sim_ack(phone,Channel::Data);gateway_tick();
    body[1]=0;body[3]=uint8_t(phone_gateway::Present|phone_gateway::Internet|phone_gateway::Validated|phone_gateway::Cellular);
    n=pack(PGKind::Reply,2,body,sizeof(body));
    uint8_t gateway_fragment[value_bytes]{};
    auto frag_n=encode_fragment(gateway_fragment,2,0,uint16_t(n),msg);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,gateway_fragment,frag_n)==W::Accepted);gateway_tick();
    auto cs=connectivity_manager_status();
    CHECK(cs.phone_fresh&&cs.phone_generation&&cs.phone.network==body[3]&&cs.internet.readiness==Ready::PhoneRelayUnavailable&&!cs.internet.usable());
    const auto previous_phone_generation=cs.phone_generation;
    internet_policy=false;CHECK(connectivity_manager_status().internet.readiness==Ready::InternetDisabled);
    internet_policy=true;
    // An event updates network state but cannot widen a service offer.
    body[3]=0;n=pack(PGKind::Update,0,body,sizeof(body));
    frag_n=encode_fragment(gateway_fragment,3,0,uint16_t(n),msg);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,gateway_fragment,frag_n)==W::Accepted);gateway_tick();
    CHECK(connectivity_manager_status().internet.readiness==Ready::PhoneNoInternet);
    CHECK(connectivity_manager_refresh_phone());gateway_tick();gateway_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==3&&phone_gateway::decode(output.bytes+fragment_header_bytes,output.length-fragment_header_bytes,ph)&&ph.id==3);
    smart_gatt_sim_ack(phone,Channel::Data);gateway_tick();
    body[1]=phone_gateway::TcpRelay;body[3]=uint8_t(phone_gateway::Present|phone_gateway::Internet|phone_gateway::Validated);
    n=pack(PGKind::Reply,3,body,sizeof(body));frag_n=encode_fragment(gateway_fragment,4,0,uint16_t(n),msg);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,gateway_fragment,frag_n)==W::Accepted);gateway_tick();
    cs=connectivity_manager_status();CHECK(cs.internet.gateway==Gateway::BlePhone&&cs.internet.readiness==Ready::Ready&&cs.internet.usable());
    // GATT fallback uses the same relay envelope, no separate protocol.
    auto gatt_stream=connectivity_manager_reserve_https("Weather","a.io");CHECK(gatt_stream);
    CHECK(phone_relay_submit(gatt_stream,Op::Open,hostname,4));gateway_tick();gateway_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==4&&phone_gateway::decode(output.bytes+fragment_header_bytes,output.length-fragment_header_bytes,ph)&&ph.service==2&&ph.operation==1);
    smart_gatt_sim_ack(phone,Channel::Data);gateway_tick();
    n=relay_reply(Op::Open,2,ok,1);frag_n=encode_fragment(gateway_fragment,5,0,uint16_t(n),msg);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,gateway_fragment,frag_n)==W::Accepted);gateway_tick();
    CHECK(phone_relay_take(gatt_stream,reply_bytes,sizeof(reply_bytes))==1);
    CHECK(phone_relay_submit(gatt_stream,Op::Close,nullptr,0));gateway_tick();gateway_tick();
    CHECK(smart_gatt_sim_indication(output)&&le16(output.bytes)==5&&phone_gateway::decode(output.bytes+fragment_header_bytes,output.length-fragment_header_bytes,ph)&&ph.service==2&&ph.operation==4);
    smart_gatt_sim_ack(phone,Channel::Data);gateway_tick();
    n=relay_reply(Op::Close,3,ok,1);frag_n=encode_fragment(gateway_fragment,6,0,uint16_t(n),msg);
    CHECK(smart_gatt_sim_write(phone,Channel::Data,gateway_fragment,frag_n)==W::Accepted);gateway_tick();
    CHECK(phone_relay_take(gatt_stream,reply_bytes,sizeof(reply_bytes))==1);phone_relay_release(gatt_stream);
    // Disconnect and re-negotiate CoC. No prior service state survives.
    CHECK(smart_link_manager_yield());gateway_tick();CHECK(!connectivity_manager_status().phone_generation);
    ticks+=20001;gateway_tick();CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);gateway_tick();smart_gatt_sim_security(true,true,true);gateway_tick();
    CHECK(select_coc(64,true,true,true));smart_gatt_sim_ack(phone,Channel::Control);CHECK(smart_coc_sim_connect(phone));gateway_tick();gateway_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==8&&le16(returned)==1);
    CHECK(smart_coc_sim_receive(phone,coc_reply,sizeof(coc_reply)));gateway_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&le16(returned)==2&&
        phone_gateway::decode(returned+4,result_len-4,ph)&&ph.kind==PGKind::Request&&ph.id==2);
    cs=connectivity_manager_status();CHECK(cs.phone_generation!=previous_phone_generation&&!cs.phone_fresh);
    body[1]=phone_gateway::TcpRelay;body[3]=uint8_t(phone_gateway::Present|phone_gateway::Internet|phone_gateway::Validated|phone_gateway::Wifi);
    n=pack(PGKind::Reply,2,body,sizeof(body));uint8_t service_record[max_frame_bytes+4]{};
    put16(service_record,2);put16(service_record+2,uint16_t(n));memcpy(service_record+4,msg,n);
    CHECK(smart_coc_sim_receive(phone,service_record,n+4));gateway_tick();
    cs=connectivity_manager_status();CHECK(cs.phone_fresh&&cs.phone.network==body[3]&&cs.internet.usable());
    auto stream=connectivity_manager_reserve_https("Weather","a.io");CHECK(stream&&phone_relay_limit(stream)==64);
    CHECK(phone_relay_submit(stream,Op::Open,hostname,4));gateway_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&phone_gateway::decode(returned+4,result_len-4,ph)&&ph.service==2&&ph.operation==1&&ph.id==2);
    n=relay_reply(Op::Open,2,ok,1);put16(service_record,3);put16(service_record+2,uint16_t(n));memcpy(service_record+4,msg,n);
    CHECK(smart_coc_sim_receive(phone,service_record,n+4));gateway_tick();
    CHECK(phone_relay_take(stream,reply_bytes,sizeof(reply_bytes))==1);
    CHECK(phone_relay_submit(stream,Op::Close,nullptr,0));gateway_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&phone_gateway::decode(returned+4,result_len-4,ph)&&ph.service==2&&ph.operation==4&&ph.id==3);
    n=relay_reply(Op::Close,3,ok,1);put16(service_record,4);put16(service_record+2,uint16_t(n));memcpy(service_record+4,msg,n);
    CHECK(smart_coc_sim_receive(phone,service_record,n+4));gateway_tick();
    CHECK(phone_relay_take(stream,reply_bytes,sizeof(reply_bytes))==1);phone_relay_release(stream);
    ticks+=phone_gateway::status_fresh_ms;gateway_tick();CHECK(!connectivity_manager_status().phone_fresh&&smart_gatt_persistent());
    // A legacy persistent peer that does not echo the new feature stays
    // online and receives no gateway request, so its Stage 4 app is intact.
    CHECK(smart_link_manager_yield());ticks+=20001;gateway_tick();CHECK(smart_gatt_persistent());
    smart_gatt_sim_connect(phone);gateway_tick();smart_gatt_sim_security(true,true,true);gateway_tick();
    CHECK(select_coc(64,true,true,false));smart_gatt_sim_ack(phone,Channel::Control);CHECK(smart_coc_sim_connect(phone));gateway_tick();gateway_tick();
    CHECK(smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&result_len==8&&le16(returned)==1);
    CHECK(smart_coc_sim_receive(phone,coc_reply,sizeof(coc_reply)));gateway_tick();
    cs=connectivity_manager_status();CHECK(cs.phone_generation&&cs.phone_state==PGState::Unsupported&&!cs.phone_fresh);
    CHECK(!connectivity_manager_refresh_phone()&&!smart_coc_sim_take_tx(returned,sizeof(returned),result_len)&&smart_gatt_persistent());
    radio_set_mode_policy(K::Bluetooth,M::Off);gateway_tick();CHECK(!connectivity_manager_status().phone_generation&&!smart_gatt_active());
    wifi_connected_fixture=true;CHECK(connectivity_manager_status().internet.gateway==Gateway::Wifi);
    internet_policy=false;CHECK(!connectivity_manager_status().internet.usable()&&connectivity_manager_status().local.usable());
    wifi_connected_fixture=false;radio_set_mode_policy(K::Bluetooth,M::Auto);
    CHECK(smart_link_manager_forget()&&!tw_memory::stats(MemoryOwner::Bluetooth).bytes);
    return 0;
}
