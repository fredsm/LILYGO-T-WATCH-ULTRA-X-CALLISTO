#include <WiFi.h>
#include <esp_bt.h>
#include "../../src/network_access.h"
#include "../../src/wifi_screen.h"
#include "../../src/wifi_audit_screen.h"
#include "../../src/shortcut_registry.h"
#include "../../src/tool_policy.h"
#include <cstring>
#include "../../src/radio_control.h"
#include "../../src/gps_manager.h"
#include "../../src/gps_external.h"
#include "../../src/gps_idle.h"
#include "../../src/power_manager.h"
#include "../../src/pin_lock_screen.h"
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
bool set_mode(RadioKind k,RadioMode m){
    if(!radio_control_set_mode(k,m))return false;
    // The click only changes policy; the deferred simulator worker runs
    // during subsequent loop passes.
    for(int i=0;i<4;++i)radio_control_tick();
    return true;
}
lv_obj_t* find_label(lv_obj_t* o,const char* text){
    if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),text))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* l=find_label(lv_obj_get_child(o,i),text))return l;return nullptr;
}
}
int main(){
    // No stale, duplicate, poor or drifting fix may qualify as stationary.
    GpsStationaryWindow window;
    GpsSnapshot point;
    point.valid=point.speed_valid=point.receiver_fix_known=point.hdop_valid=true;
    point.satellites=7;point.receiver_quality=1;point.fix_type=3;point.hdop=1;
    point.fix_ms=0xfffffff0u;
    CHECK(!window.sample(point,point.fix_ms));
    point.fix_ms+=1000;
    CHECK(!window.sample(point,point.fix_ms) && window.elapsed()==1000);
    CHECK(!window.sample(point,point.fix_ms+1000) && window.elapsed()==1000);
    CHECK(!window.sample(point,point.fix_ms+5000) && !window.elapsed());
    for(int i=0;i<90;++i){point.fix_ms+=1000;CHECK(!window.sample(point,point.fix_ms));}
    point.lon+=0.0002;point.fix_ms+=1000;
    CHECK(!window.sample(point,point.fix_ms) && !window.elapsed());
    point.fix_ms+=1000;CHECK(!window.sample(point,point.fix_ms) && window.elapsed()==1000);
    point.hdop=4;point.fix_ms+=1000;
    CHECK(!window.sample(point,point.fix_ms) && !window.elapsed());
    point.hdop=1;point.fix_ms+=1000;CHECK(!window.sample(point,point.fix_ms));
    point.fix_ms+=6000;CHECK(!window.sample(point,point.fix_ms) && !window.elapsed());
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    sim::initialize_screens(sim::create_clock());
    using K=RadioKind;using M=RadioMode;
    for(auto k:{K::Wifi,K::Bluetooth,K::LoRa,K::Gps,K::Nfc})CHECK(radio_mode(k)==M::Auto&&!radio_control_powered(k));
    // External mode does not claim the physical GPS rail for Maps. Explicit
    // receiver users remain independent and the default can be restored.
    {
        auto original=gps_external::config();auto external=original;
        external.mode=gps_external::Mode::External;std::strcpy(external.url,"http://192.168.4.1:8080/location");
        CHECK(gps_external::save(external)&&gps_manager_acquire(GpsClient::Map));
        CHECK(gps_manager_has_owner(GpsClient::Map)&&!gps_manager_powered()&&gps_manager_location_active());
        const char reply[]="{\"version\":1,\"latitude\":35,\"longitude\":-80,\"accuracy_m\":5,\"timestamp\":\"2026-12-18T14:30:00Z\",\"valid\":true}";
        int64_t utc=0;CHECK(gps_external::iso("2026-12-18T14:30:00Z",utc));
        CHECK(gps_external::sim_publish(reply,sizeof(reply)-1,utc,millis()));
        CHECK(gps_manager_has_fix()&&gps_manager_fix().external&&!gps_manager_internal_has_fix());
        gps_manager_release(GpsClient::Map);CHECK(!gps_manager_has_fix()&&!gps_external::snapshot().valid);
        CHECK(gps_external::save(original));
    }
    // The requested policy is immediate, actual power is deferred. Repeated
    // taps cannot interrupt driver transactions or restart a stopping radio.
    CHECK(radio_control_set_mode(K::Wifi,M::On));
    CHECK(radio_mode(K::Wifi)==M::On&&radio_control_pending(K::Wifi)&&!radio_control_powered(K::Wifi));
    CHECK(!radio_control_set_mode(K::Wifi,M::Off));
    pump();CHECK(radio_control_driver_busy()&&!radio_control_powered(K::Wifi));
    pump();CHECK(!radio_control_pending(K::Wifi)&&radio_control_powered(K::Wifi));
    CHECK(radio_control_set_mode(K::Wifi,M::Off));
    CHECK(!radio_mode_allows(K::Wifi)&&radio_control_powered(K::Wifi));
    CHECK(!radio_control_set_mode(K::Wifi,M::Auto));
    pump();CHECK(radio_control_driver_busy());pump();
    CHECK(!radio_control_pending(K::Wifi)&&!radio_control_powered(K::Wifi));
    CHECK(set_mode(K::Wifi,M::Auto));
    CHECK(!strcmp(radio_mode_name(M::Auto),"Auto"));
    CHECK(wifi_manager_set_powered(true));
    wifi_manager_idle_link(true,100);
    wifi_manager_idle_link(true,30099);
    CHECK(!radio_control_driver_busy() && wifi_manager_powered());
    wifi_manager_idle_link(true,30100);
    CHECK(radio_control_driver_busy());
    WiFi.connected=true; // a late association wins before the worker executes
    radio_control_tick();
    CHECK(wifi_manager_powered() && wifi_manager_connected());
    WiFi.connected=false;
    wifi_manager_idle_link(true,31000);
    wifi_manager_idle_link(true,61000);
    radio_control_tick();
    CHECK(!wifi_manager_powered() && radio_mode(K::Wifi)==M::Auto);
    // Simulate an incomplete BLE teardown. An arriving GATT user must
    // win even after the idle worker has been queued. Exercise millis wrap.
    const uint32_t origin=UINT32_MAX-9000;
    const auto before_idle=radio_control_idle_stats();
    sim_ble_active=true;
    for(unsigned i=0;i<30;++i)radio_control_idle_sample(origin+i*1000,true,false,false);
    CHECK(!radio_control_driver_busy() && radio_control_idle_stats().episodes==before_idle.episodes+1);
    radio_control_idle_sample(origin+30000,true,false,false);
    CHECK(radio_control_driver_busy() && ble_stack_acquire());
    radio_control_tick();
    CHECK(bluetooth_manager_powered() && radio_control_idle_stats().skipped==before_idle.skipped+1);
    ble_stack_release();
    sim_ble_active=true;
    for(unsigned i=31;i<=61;++i)radio_control_idle_sample(origin+i*1000,true,false,false);
    CHECK(radio_control_driver_busy());radio_control_tick();
    CHECK(!bluetooth_manager_powered() && radio_control_idle_stats().released==before_idle.released+1);
    CHECK(bluetooth_manager_set_powered(true));
    for(unsigned i=62;i<=94;++i)radio_control_idle_sample(origin+i*1000,true,false,false);
    CHECK(!radio_control_driver_busy() && bluetooth_manager_manual_powered());
    CHECK(bluetooth_manager_set_powered(false));
    // Network policy: separate from radio policy, local addresses, wire headers,
    // sanitized log metadata, bounded storage, and actual UI toggle/navigation.
    CHECK(!network_access_enabled()&&network_access_log_available());
    // UTC formatting must not depend on POSIX-only gmtime_r or local timezone.
    NetworkActivity timestamp{};char stamp[32];timestamp.uptime_ms=12345;
    network_activity_format_time(timestamp,stamp,sizeof(stamp));CHECK(!strcmp(stamp,"+12s"));
    timestamp.epoch=1700000000u;
    network_activity_format_time(timestamp,stamp,sizeof(stamp));CHECK(!strcmp(stamp,"22:13:20 UTC"));
    timestamp.epoch=1700006399u;
    network_activity_format_time(timestamp,stamp,sizeof(stamp));CHECK(!strcmp(stamp,"23:59:59 UTC"));
    ++timestamp.epoch;
    network_activity_format_time(timestamp,stamp,sizeof(stamp));CHECK(!strcmp(stamp,"00:00:00 UTC"));
    CHECK(network_ipv4_local(0x0a000001)&&network_ipv4_local(0xac1f0001)&&network_ipv4_local(0xc0a80401));
    CHECK(!network_ipv4_local(0xac200001)&&!network_ipv4_local(0x08080808));
    CHECK(network_ipv4_local(0xcb007102,0xcb007101,0xffffff00)&&!network_ipv4_local(0x08080808,0xcb007101,0xffffff00));
    CHECK(!network_ipv4_local(0x08080808,0xcb007101,0));
    CHECK(network_access_url("Assist","http://192.168.4.20:8082/api/voice?secret=never-log"));
    CHECK(!network_access_url("SDK","https://example.com/private?key=never-log"));
    CHECK(!network_access_url("SDK","https://user:pass@example.com/"));
    NetworkActivity entry{};CHECK(network_activity_read(0,entry)&&!entry.allowed&&!strcmp(entry.destination,"example.com"));
    CHECK(network_activity_read(1,entry)&&entry.allowed&&entry.local&&!strcmp(entry.destination,"192.168.4.20"));
    CHECK(network_access_url("IPv6","http://[fd00::1]:8080/local"));
    CHECK(network_access_url("IPv6","http://[::ffff:192.168.4.20]/"));
    CHECK(!network_access_url("IPv6","http://[2001:4860::8888]/"));
    CHECK(!network_access_url("IPv6","http://[fd00:::1]/"));
    uint8_t packet4[20]={0x45};packet4[9]=17;packet4[16]=8;packet4[17]=8;packet4[18]=8;packet4[19]=8;
    CHECK(!network_access_check_packet(0x800,packet4,sizeof(packet4))); // public DNS/UDP
    packet4[16]=192;packet4[17]=168;CHECK(network_access_check_packet(0x800,packet4,sizeof(packet4)));
    CHECK(!network_access_check_packet(0x800,packet4,19));
    uint8_t packet6[40]={0x60};packet6[6]=6;packet6[24]=0x20;packet6[25]=1;
    CHECK(!network_access_check_packet(0x86dd,packet6,sizeof(packet6)));
    packet6[24]=0xfd;CHECK(network_access_check_packet(0x86dd,packet6,sizeof(packet6)));
    packet6[24]=0xfe;packet6[25]=0x80;CHECK(network_access_check_packet(0x86dd,packet6,sizeof(packet6)));
    CHECK(network_access_check_packet(0x806,nullptr,0)); // ARP
    CHECK(set_mode(K::Wifi,M::On));WiFi.begin("SIM");
    wifi_screen_show();CHECK(find_label(lv_screen_active(),"Internet Access: OFF"));
    lv_obj_t* internet=nullptr;for(unsigned i=0;i<lv_obj_get_child_count(lv_screen_active());++i){auto* o=lv_obj_get_child(lv_screen_active(),i);if(lv_obj_check_type(o,&lv_switch_class))internet=o;}
    CHECK(internet);lv_obj_add_state(internet,LV_STATE_CHECKED);lv_obj_send_event(internet,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(network_access_enabled()&&find_label(lv_screen_active(),"Internet Access: ON")&&WiFi.status()==WL_CONNECTED);
    packet4[16]=8;packet4[17]=8;
    CHECK(network_access_check_packet(0x800,packet4,sizeof(packet4))&&network_access_external("SDK","example.com","HTTPS"));
    CHECK(!network_access_url("Layout Manager","http://example.com/layout.txt"));
    CHECK(!network_access_url("Layout Manager","http://8.8.8.8/layout.txt"));
    CHECK(!network_access_url("Layout Manager","http://[2001:4860::8888]/"));
    CHECK(!network_access_url("Layout Manager","http://192.168.004.1/"));
    CHECK(!network_access_url("Layout Manager","http://192.168.4.1:99999/"));
    CHECK(!network_access_url("Layout Manager","http://192.168.4.1:443@evil.example/"));
    CHECK(!network_access_url("Layout Manager","http://192.168.4.1\\evil.example/"));
    CHECK(!network_access_host("Assist","public.example","HTTP"));
    CHECK(!network_access_external("Test","example.com","HTTP"));
    CHECK(network_access_url("Layout Manager","https://example.com/layout.txt"));
    CHECK(network_access_url("Assist","http://192.168.4.2:8082/api"));
    CHECK(network_access_url("LAN IPv6","http://[fd00::1]:8080/"));
    network_access_load();CHECK(network_access_enabled());
    lv_obj_clear_state(internet,LV_STATE_CHECKED);lv_obj_send_event(internet,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(!network_access_enabled()&&WiFi.status()==WL_CONNECTED&&radio_mode(K::Wifi)==M::On);
    network_access_load();CHECK(!network_access_enabled());
    packet4[16]=8;packet4[17]=8;CHECK(!network_access_check_packet(0x800,packet4,sizeof(packet4))); // existing connection loses egress
    CHECK(network_access_check_ip4("test",0xc0a80401,"TCP"));CHECK(network_access_check_ip4("test",0xc0a80401,"TCP"));
    CHECK(network_activity_read(0,entry)&&entry.count==2);
    for(unsigned i=0;i<NETWORK_ACTIVITY_CAPACITY+8;++i)CHECK(network_access_check_ip4("test",0xc0a80500+i,"TCP"));
    CHECK(network_activity_count()==NETWORK_ACTIVITY_CAPACITY);
    CHECK(tool_catalog_open(ToolId::WifiAudit));auto* log=find_label(lv_screen_active(),"Network Activity Log");CHECK(log);
    lv_obj_send_event(lv_obj_get_parent(log),LV_EVENT_CLICKED,nullptr);CHECK(find_label(lv_screen_active(),"Refresh"));
    auto* clear=find_label(lv_screen_active(),"Clear");CHECK(clear);lv_obj_send_event(lv_obj_get_parent(clear),LV_EVENT_CLICKED,nullptr);
    CHECK(network_activity_count()==0&&find_label(lv_screen_active(),"No activity recorded yet."));
    CHECK(wifi_audit_screen_back()&&find_label(lv_screen_active(),"Network Activity Log"));
    CHECK(tool_policy_set("tool:wifi-audit/network-activity",false)&&!tool_catalog_open(ToolId::NetworkActivity));
    CHECK(tool_policy_set("tool:wifi-audit/network-activity",true));
    CHECK(set_mode(K::Wifi,M::Off));CHECK(!radio_control_powered(K::Wifi));
    CHECK(set_mode(K::Wifi,M::Auto));sim::show_home();
    // Old three-byte preference record is preserved; the new entries default.
    {Preferences p;CHECK(p.begin("radio_modes",false));uint8_t old[]={0,2,1};
     CHECK(p.putBytes("modes",old,sizeof(old))==sizeof(old));p.end();}
    radio_control_load();
    CHECK(radio_mode(K::Wifi)==M::Auto&&radio_mode(K::Bluetooth)==M::Off&&radio_mode(K::LoRa)==M::On);
    CHECK(radio_mode(K::Gps)==M::Auto&&radio_mode(K::Nfc)==M::Auto);
    CHECK(set_mode(K::LoRa,M::Auto));
    CHECK(gps_manager_acquire(GpsClient::Car)&&gps_manager_acquire(GpsClient::Map));
    CHECK(set_mode(K::Gps,M::On)&&gps_manager_has_owner(GpsClient::Manual));
    gps_manager_release(GpsClient::Car);CHECK(set_mode(K::Gps,M::Auto));
    CHECK(gps_manager_powered()&&gps_manager_has_owner(GpsClient::Map)&&!gps_manager_has_owner(GpsClient::Manual));
    gps_manager_pause_foreground();CHECK(!gps_manager_powered());
    CHECK(set_mode(K::Gps,M::Off));gps_manager_resume_foreground();
    for(unsigned i=0;i<unsigned(GpsClient::Count);++i)CHECK(!gps_manager_acquire(GpsClient(i)));
    CHECK(!gps_manager_powered()&&!timezone_sync_now());
    meshtastic_set_position_sharing(true,60000);CHECK(!meshtastic_position_sharing_enabled());
    CHECK(set_mode(K::Gps,M::Auto));
    CHECK(gps_manager_acquire(GpsClient::TimeSync)&&gps_manager_powered());
    gps_manager_release(GpsClient::TimeSync);CHECK(gps_manager_powered()&&!gps_manager_owners()&&gps_manager_cooldown_remaining()>0);
    lv_tick_inc(gps_manager_cooldown_setting()-1);gps_manager_tick();CHECK(gps_manager_powered());
    CHECK(gps_manager_acquire(GpsClient::TimeSync)&&!gps_manager_cooldown_remaining());
    gps_manager_release(GpsClient::TimeSync);lv_tick_inc(gps_manager_cooldown_setting());gps_manager_tick();CHECK(!gps_manager_powered());
    CHECK(set_mode(K::Gps,M::On)&&gps_manager_powered());
    CHECK(gps_manager_acquire(GpsClient::Survey));gps_manager_release(GpsClient::Survey);
    CHECK(gps_manager_powered());
    // A manual-only receiver may rest, but must retain On and restore on
    // new demand without waiting for the periodic radio reconciliation.
    // The stationary scenario advances 367 s before normal motion wake.
    // Keep this independent of the five-minute PIN lock (which vetoes Maps retention).
    const auto saved_autolock=power_get_autolock_timeout();
    power_set_autolock_timeout(600000,millis());
    power_set_save_enabled(true);
    gps_manager_smart_idle(true);
    sim::hardware.gps_fix=true;sim::hardware.gps_speed=0;sim::hardware.satellites=8;
    auto gps_seconds=[](int count){
        while(count--){lv_tick_inc(1000);gps_manager_tick();}
    };
    gps_seconds(120);CHECK(gps_manager_powered());
    sim::hardware.gps_speed=6;gps_seconds(1);
    CHECK(!gps_manager_power_stats().stationary_ms);
    sim::hardware.gps_speed=0;
    CHECK(gps_manager_acquire(GpsClient::Track));
    gps_seconds(125);CHECK(gps_manager_powered());
    gps_manager_release(GpsClient::Track);
    gps_seconds(121);radio_control_tick();
    CHECK(!gps_manager_powered() && gps_manager_power_stats().suspended && radio_mode(K::Gps)==M::On);
    screenoff();CHECK(power_motion_wake(millis()));gps_manager_tick();
    CHECK(!power_lifecycle_stats().motion_glance && gps_manager_powered());
    CHECK(gps_manager_acquire(GpsClient::Map) && gps_manager_powered());
    gps_manager_release(GpsClient::Map);
    screenon();CHECK(!pin_lock_active());
    power_set_autolock_timeout(saved_autolock,millis());
    gps_manager_smart_idle(true);
    sim::hardware.gps_fix=false;gps_seconds(300);CHECK(gps_manager_powered());
    gps_seconds(1);CHECK(gps_manager_power_stats().suspended);
    gps_manager_smart_idle(false);gps_manager_tick();CHECK(gps_manager_powered());
    gps_manager_smart_idle(true);gps_seconds(301);
    CHECK(gps_manager_power_stats().suspended && set_mode(K::Gps,M::Off));
    gps_manager_smart_idle(false);gps_manager_tick();
    CHECK(!gps_manager_powered() && !gps_manager_owners());
    CHECK(set_mode(K::Gps,M::Auto));
    CHECK(gps_manager_acquire(GpsClient::Map));
    CHECK(!pin_lock_active()&&!sim::hardware.gps_fix);
    gps_manager_pause_foreground();CHECK(gps_manager_power_stats().map_wait);
    gps_seconds(119);
    CHECK(gps_manager_powered() && gps_manager_power_stats().map_wait);
    gps_seconds(1);CHECK(!gps_manager_powered());
    gps_manager_resume_foreground();CHECK(gps_manager_powered());
    gps_manager_pause_foreground();sim::hardware.gps_fix=true;gps_seconds(1);
    CHECK(gps_manager_cooldown_remaining() && gps_manager_power_stats().measured);
    gps_manager_resume_foreground();
    CHECK(gps_manager_has_owner(GpsClient::Map) && !gps_manager_cooldown_remaining());
    gps_manager_release(GpsClient::Map);
    power_set_save_enabled(false);
    CHECK(set_mode(K::Gps,M::On)&&gps_manager_powered());
    CHECK(spi_bus_lifecycle_begin());
    CHECK(set_mode(K::Nfc,M::On)&&!nfc_reader_powered());
    spi_bus_lifecycle_end();pump();CHECK(nfc_reader_manual_powered());
    auto id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id&&nfc_reader_powered());
    CHECK(set_mode(K::Nfc,M::Auto));
    CHECK(nfc_reader_status(id)==NfcReadStatus::Pending&&!nfc_reader_manual_powered()&&nfc_reader_powered());
    nfc_reader_tick();NfcReadResult result;CHECK(nfc_reader_take(id,result)&&!nfc_reader_powered());
    CHECK(nfc_reader_acquire(NfcOwner::Writer));CHECK(set_mode(K::Nfc,M::On));
    CHECK(nfc_reader_manual_powered());nfc_reader_release(NfcOwner::Writer);CHECK(nfc_reader_powered());
    // Smart Power releases On without rewriting the selected mode.
    radio_control_nfc_idle(true);radio_control_tick();pump();
    CHECK(!nfc_reader_powered() && radio_mode(K::Nfc)==M::On);
    CHECK(!nfc_reader_acquire(NfcOwner::Writer) && !nfc_reader_request(NfcReadMode::Ndef));
    radio_control_nfc_idle(false);radio_control_tick();CHECK(nfc_reader_manual_powered());
    CHECK(nfc_reader_acquire(NfcOwner::Writer));
    radio_control_nfc_idle(true);radio_control_tick();
    CHECK(nfc_reader_powered() && nfc_reader_owner()==NfcOwner::Writer);
    nfc_reader_release(NfcOwner::Writer);CHECK(!nfc_reader_powered());
    radio_control_nfc_idle(false);radio_control_tick();
    CHECK(set_mode(K::Nfc,M::Auto) && !nfc_reader_powered());
    NFCReader.tag_present=false;
    id=nfc_reader_foreground(NfcReadMode::Ndef);CHECK(id);
    lv_tick_inc(60001);nfc_reader_tick();CHECK(nfc_reader_status(id)==NfcReadStatus::Pending);
    radio_control_nfc_idle(true);radio_control_tick();
    CHECK(nfc_reader_paused() && !nfc_reader_powered());
    lv_tick_inc(31000);nfc_reader_tick();nfc_reader_resume(id);CHECK(!nfc_reader_powered());
    radio_control_nfc_idle(false);radio_control_tick();CHECK(!nfc_reader_powered());
    nfc_reader_resume(id+1);CHECK(!nfc_reader_powered());
    nfc_reader_resume(id);CHECK(nfc_reader_powered() && !nfc_reader_paused());
    NFCReader.tag_present=true;nfc_reader_tick();
    CHECK(nfc_reader_take(id,result) && result.status==NfcReadStatus::Ok && !nfc_reader_powered());
    id=nfc_reader_foreground(NfcReadMode::CardInfo);CHECK(id);
    radio_control_nfc_idle(true);radio_control_tick();CHECK(nfc_reader_paused());
    CHECK(set_mode(K::Nfc,M::Off));radio_control_nfc_idle(false);nfc_reader_resume(id);
    CHECK(!nfc_reader_powered() && nfc_reader_take(id,result) && result.status==NfcReadStatus::Cancelled);
    CHECK(set_mode(K::Nfc,M::On));
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);
    CHECK(set_mode(K::Nfc,M::Off)&&!nfc_reader_powered());
    CHECK(nfc_reader_take(id,result)&&result.status==NfcReadStatus::Cancelled);
    for(auto owner:{NfcOwner::Reader,NfcOwner::Writer,NfcOwner::Mifare,NfcOwner::Emulator})CHECK(!nfc_reader_acquire(owner));
    CHECK(!nfc_reader_request(NfcReadMode::CardInfo)&&!nfc_reader_set_powered(true));
    CHECK(set_mode(K::Nfc,M::Auto));
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id&&nfc_reader_powered());nfc_reader_tick();
    CHECK(nfc_reader_take(id,result)&&!nfc_reader_powered());
    // GPS and NFC do not participate in the WiFi/BLE SRAM conflict.
    CHECK(set_mode(K::Nfc,M::On)&&nfc_reader_powered()&&gps_manager_powered());
    CHECK(set_mode(K::Bluetooth,M::On));
    CHECK(bluetooth_manager_powered()&&bluetooth_manager_manual_powered());
    CHECK(ble_scan_add(scan));ble_scan_remove(scan);CHECK(bluetooth_manager_powered());
    CHECK(ble_scan_add(scan));CHECK(set_mode(K::Bluetooth,M::Auto));
    CHECK(bluetooth_manager_powered()&&!bluetooth_manager_manual_powered());ble_scan_remove(scan);
    CHECK(!bluetooth_manager_powered());
    CHECK(ble_scan_add(scan));CHECK(set_mode(K::Bluetooth,M::Off));
    CHECK(!bluetooth_manager_powered()&&!ble_scan_active()&&!ble_scan_add(scan)&&!ble_stack_acquire());
    CHECK(set_mode(K::Wifi,M::On));CHECK(wifi_manager_powered());
    CHECK(set_mode(K::Bluetooth,M::On));CHECK(!bluetooth_manager_powered());
    CHECK(radio_mode(K::Bluetooth)==M::On);
    CHECK(set_mode(K::Wifi,M::Off));pump();
    CHECK(!wifi_manager_powered()&&bluetooth_manager_powered());
    CHECK(!wifi_discovery_start()&&!wifi_manager_set_powered(true));
    CHECK(set_mode(K::Bluetooth,M::Auto));CHECK(!bluetooth_manager_powered());
    CHECK(set_mode(K::Wifi,M::Auto));
    CHECK(wifi_discovery_start());CHECK(wifi_manager_powered());
    CHECK(set_mode(K::Wifi,M::Off));CHECK(!wifi_manager_powered());
    CHECK(wifi_discovery_state()==WifiDiscoveryState::Cancelled);
    CHECK(set_mode(K::LoRa,M::On));
    CHECK(sx1262_powered()&&!meshtastic_is_active()&&!subghz_active());
    meshtastic_set_active(true);CHECK(meshtastic_is_active()&&sx1262_powered());
    meshtastic_set_active(false);CHECK(sx1262_powered());
    CHECK(set_mode(K::LoRa,M::Auto));CHECK(!sx1262_powered());
    CHECK(pager_start(915,PAGER_POCSAG_1200));CHECK(sx1262_powered());
    CHECK(set_mode(K::LoRa,M::Off));CHECK(!pager_is_running()&&!sx1262_powered());
    meshtastic_set_active(true);CHECK(!meshtastic_is_active());
    CHECK(set_mode(K::LoRa,M::Auto));meshtastic_set_active(true);
    CHECK(sx1262_powered()&&meshtastic_is_active());
    meshtastic_set_active(false);CHECK(!sx1262_powered());
    CHECK(set_mode(K::LoRa,M::On));CHECK(sx1262_powered());
    // Simulate a boot after rail reset. Load stored preferences; recovery
    // preserves the mode, yet does not power devices automatically.
    sx1262_power_boot_off();radio_set_mode_policy(K::LoRa,M::Off);radio_control_load();
    CHECK(radio_mode(K::LoRa)==M::On&&radio_mode(K::Wifi)==M::Off);
    gps_manager_force_off();nfc_reader_stop_all();
    CHECK(radio_mode(K::Gps)==M::On&&radio_mode(K::Nfc)==M::On);
    radio_control_begin(true);pump();CHECK(!sx1262_powered()&&!gps_manager_powered()&&!nfc_reader_powered());
    CHECK(set_mode(K::Gps,M::On)&&gps_manager_powered());
    CHECK(set_mode(K::Nfc,M::On)&&nfc_reader_powered());
    CHECK(set_mode(K::Gps,M::Auto)&&gps_manager_powered());
    CHECK(!gps_manager_owners()&&gps_manager_cooldown_remaining()>0);
    lv_tick_inc(gps_manager_cooldown_setting());gps_manager_tick();CHECK(!gps_manager_powered());
    CHECK(set_mode(K::Nfc,M::Auto)&&!nfc_reader_powered());
    CHECK(set_mode(K::LoRa,M::On));CHECK(sx1262_powered());
    CHECK(set_mode(K::LoRa,M::Auto));CHECK(!sx1262_powered());
    lv_deinit();return 0;
}
