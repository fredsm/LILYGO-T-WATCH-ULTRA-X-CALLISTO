#include "ble_nimble_host.h"
#ifndef TWATCH_SIMULATOR
#include <nimconfig.h>
#endif
#include "radio_manager.h"
#include "memory_manager.h"
#include "boot_recovery.h"
#include <Arduino.h>
#include <esp_bt.h>
#include <atomic>
#include <cstring>

#ifdef TWATCH_SIMULATOR
namespace {
bool ready=false, scanning=false, fail_start=false, fail_scan=false, fail_stop=false, stop_pending=false;
bool adv=false,fail_adv_start=false,fail_adv_stop=false;
uint32_t adv_started=0,adv_duration=0;
unsigned sim_connections=0;
uint16_t sim_authenticated=0xffff;
BleIntervalSink interval_sink=nullptr;
BleReportSink sink=nullptr;
BleHostWork work_callback=nullptr;
}
BleIntervalRequest sim_link_request{};
int sim_link_error=0;
void ble_host_sim_fail(bool start,bool scan,bool stop){fail_start=start;fail_scan=scan;fail_stop=stop;}
bool ble_host_start(BleReportSink cb){
    if(fail_start||stop_pending){radio_note_failure(RadioFailure::Driver,"NimBLE simulated start");return false;}
    sink=cb;ready=sim_ble_active=true;return true;
}
bool ble_host_stop(){
    if(fail_stop){ready=false;stop_pending=true;radio_note_failure(RadioFailure::Driver,"NimBLE simulated stop");return false;}
    ready=scanning=sim_ble_active=stop_pending=adv=false;sink=nullptr;interval_sink=nullptr;work_callback=nullptr;sim_connections=0;sim_authenticated=0xffff;return true;
}
bool ble_host_ready(){return ready&&sim_ble_active;}
bool ble_host_register_work(BleHostWork cb){if(!ble_host_ready()||!cb||work_callback)return false;work_callback=cb;return true;}
void ble_host_post_work(){if(ble_host_ready()&&work_callback)work_callback();}
bool ble_host_scan_start(){
    if(!ble_host_ready()||fail_scan){radio_note_failure(RadioFailure::Driver,"NimBLE simulated scan");return false;}
    scanning=true;return true;
}
bool ble_host_scan_stop(){scanning=false;return true;}
bool ble_host_scanning(){return scanning&&ble_host_ready();}
bool ble_host_address(uint8_t a[6]){
    if(!ble_host_ready()||!a)return false;
    const uint8_t mac[]={2,0,0,0,0,1};memcpy(a,mac,6);return true;
}
uint8_t ble_host_address_type(){return BLE_ADDRESS_PUBLIC;}
unsigned ble_host_connections(){return ble_host_ready()?sim_connections:0;}
void ble_host_sim_set_connections(unsigned count){sim_connections=count;if(!count)sim_authenticated=0xffff;}
void ble_host_sim_set_authenticated(uint16_t handle){sim_authenticated=handle;sim_connections=handle==0xffff?0:1;}
void ble_host_sim_advertising_failure(bool start,bool stop){fail_adv_start=start;fail_adv_stop=stop;}
bool ble_host_advertise(const uint8_t* data,uint8_t length,uint16_t,uint32_t duration){
    if(!ble_host_ready()||fail_adv_start||!data||!length||adv)return false;
    adv=true;adv_started=millis();adv_duration=duration;return true;
}
bool ble_host_advertising(){
    if(adv&&millis()-adv_started>=adv_duration)adv=false;
    return adv&&ble_host_ready();
}
bool ble_host_advertising_stop(){if(fail_adv_stop)return false;adv=false;return true;}
void ble_host_interval_sink(BleIntervalSink cb){interval_sink=cb;}
bool ble_host_link_authenticated(uint16_t handle){return ble_host_ready()&&handle!=0xffff&&handle==sim_authenticated;}
bool ble_host_interval_update(const BleIntervalRequest& request){sim_link_request=request;return ble_host_link_authenticated(request.handle)&&!sim_link_error;}
void ble_host_sim_report(const BleAdvertisement& r){if(ble_host_scanning()&&sink)sink(r);}
void ble_host_sim_sample(){
    BleAdvertisement r{};r.address[0]=2;r.address[5]=1;r.rssi=-52;r.length=30;
    const uint8_t prefix[]={29,0x16,0xfa,0xff,0x0d,2,0x21};
    memcpy(r.data,prefix,sizeof(prefix));memcpy(r.data+7,"SIM-DRONE-0001",14);
    ble_host_sim_report(r);
}
#else
#include <esp32-hal-bt.h>
#include <nvs_flash.h>
#include "nimble/esp_port/esp-hci/include/esp_nimble_hci.h"
#include "nimble/porting/nimble/include/nimble/nimble_port.h"
extern "C" {
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/util/include/host/util/util.h"
void ble_store_config_init(void);
}

namespace {
constexpr uint32_t wait_ms=3000;
std::atomic<bool> ready{false}, scanning{false}, stopping{false}, exited{true};
std::atomic<uint8_t> own_type{0};
std::atomic<unsigned> connections{0};
std::atomic<BleIntervalSink> interval_sink{nullptr};
BleReportSink sink=nullptr;
bool hci_up=false, port_up=false, stop_sent=false, event_up=false;
bool listener_up=false;
struct ble_gap_event_listener monitor{};
// Do not attach to a controller created by a second host.
bool controller_owned=false;
struct ble_hs_stop_listener stop_listener{};
struct ble_npl_event stop_event{},work_event{};
std::atomic<BleHostWork> work_callback{nullptr};
bool work_up=false;
void work_marker(ble_npl_event*){
    const auto cb=work_callback.load();
    if(ready&&!stopping&&cb)cb();
}

void reset_cb(int){ready=false;scanning=false;connections=0;}
int monitor_cb(struct ble_gap_event* ev,void*){
    if(ev->type==BLE_GAP_EVENT_CONNECT&&ev->connect.status==0)++connections;
    else if(ev->type==BLE_GAP_EVENT_DISCONNECT){if(connections) --connections;}
    else if(ev->type==BLE_GAP_EVENT_CONN_UPDATE){
        auto cb=interval_sink.load();
        if(cb){
            struct ble_gap_conn_desc d{};
            const auto handle=ev->conn_update.conn_handle;
            const bool ok=ev->conn_update.status==0&&ble_gap_conn_find(handle,&d)==0;
            cb(handle,ok,d.conn_itvl,d.conn_latency);
        }
    }
    return 0;
}
void sync_cb(){
    uint8_t type=0;
    if(!stopping && ble_hs_util_ensure_addr(0)==0 && ble_hs_id_infer_auto(0,&type)==0){
        own_type=type;ready=true;
    }
}
int gap_cb(struct ble_gap_event* event,void*){
    if(event->type==BLE_GAP_EVENT_DISC_COMPLETE){scanning=false;return 0;}
    if(event->type!=BLE_GAP_EVENT_DISC || !ready || stopping || !sink)return 0;
    const auto& d=event->disc;
    if(d.length_data>31 || (d.length_data&&!d.data))return 0;
    BleAdvertisement r{};
    for(unsigned i=0;i<6;++i)r.address[i]=d.addr.val[5-i];
    r.address_type=d.addr.type;r.event_type=d.event_type;r.rssi=d.rssi;r.length=d.length_data;
    if(r.length)memcpy(r.data,d.data,r.length);
    sink(r);
    return 0;
}
void marker(struct ble_npl_event*){}
void stopped(int status,void*){
    if(status==0)ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&stop_event);
}
void host_task(void*){
    tw_memory::stack_enter(MemoryOwner::Bluetooth,NIMBLE_HS_STACK_SIZE);
    // Match nimble_port_run, but allow an acknowledged, bounded stop.
    while(true){
        auto* ev=ble_npl_eventq_get(nimble_port_get_dflt_eventq(),BLE_NPL_TIME_FOREVER);
        if(!ev)continue;
        ble_npl_event_run(ev);
        if(ev==&stop_event)break;
    }
    tw_memory::stack_leave(MemoryOwner::Bluetooth,NIMBLE_HS_STACK_SIZE);
    exited.store(true,std::memory_order_release);
    vTaskDelete(nullptr);
}
bool wait_for(std::atomic<bool>& flag){
    const uint32_t before=millis();
    while(!flag.load(std::memory_order_acquire)&&millis()-before<wait_ms)vTaskDelay(1);
    return flag.load(std::memory_order_acquire);
}
bool checked(int result,const char* stage){
    if(result==0)return true;
    radio_note_failure(result==ESP_ERR_NO_MEM?RadioFailure::LowMemory:RadioFailure::Driver,stage,result);
    return false;
}
}

bool ble_host_ready(){return ready&&!stopping;}
bool ble_host_register_work(BleHostWork cb){
    if(!ble_host_ready()||!cb||work_up)return false;
    ble_npl_event_init(&work_event,work_marker,nullptr);work_up=true;work_callback=cb;return true;
}
void ble_host_post_work(){
    if(ble_host_ready()&&work_up)ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&work_event);
}
bool ble_host_scanning(){return scanning&&ble_host_ready();}
bool ble_host_stop(){
    ready=false;scanning=false;stopping=true;
    if(port_up&&!exited){
        if(!stop_sent){
            stop_sent=true;
            const int rc=ble_hs_stop(&stop_listener,stopped,nullptr);
            if(rc==BLE_HS_EALREADY)stopped(0,nullptr);
            else if(rc!=0){
                // The host may already have registered the stop listener.
                // Do not register that same record again or force teardown.
                checked(rc,"NimBLE host stop");return false;
            }
        }
        if(!wait_for(exited)){
            radio_note_failure(RadioFailure::Driver,"NimBLE stop timeout");return false;
        }
    }
    // Never free host memory while the host task is still using it.
    if(work_up){work_callback=nullptr;ble_npl_event_deinit(&work_event);work_up=false;}
    if(event_up){ble_npl_event_deinit(&stop_event);event_up=false;}
    if(listener_up){ble_gap_event_listener_unregister(&monitor);listener_up=false;}
    if(port_up){
        if(!checked(esp_nimble_deinit(),"NimBLE host deinit"))return false;
        port_up=hci_up=false;
    }
    if(hci_up){
        if(!checked(esp_nimble_hci_deinit(),"NimBLE HCI deinit"))return false;
        hci_up=false;
    }
    if(controller_owned){
        if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED &&
           !checked(esp_bt_controller_disable(),"BLE controller disable"))return false;
        if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_INITED &&
           !checked(esp_bt_controller_deinit(),"BLE controller deinit"))return false;
        controller_owned=false;
    }
    sink=nullptr;interval_sink=nullptr;connections=0;stop_sent=false;stopping=false;
    return esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_IDLE;
}
bool ble_host_start(BleReportSink cb){
    if(ble_host_ready())return true;
    if(port_up||hci_up||controller_owned||esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE){
        radio_note_failure(RadioFailure::Busy,"NimBLE controller not idle");return false;
    }
    // Unlike the library's convenience init(), never erase NVS on failure.
    if(!checked(nvs_flash_init(),"NimBLE NVS init"))return false;
    btStarted(); // Keep Arduino's BLE-controller support linked.
    sink=cb;stopping=false;stop_sent=false;
    esp_bt_controller_config_t cfg=BT_CONTROLLER_INIT_CONFIG_DEFAULT();
#if CONFIG_IDF_TARGET_ESP32S3
    // Match the pinned library's host/controller activity budget.
    cfg.ble_max_act=MYNEWT_VAL(BLE_MAX_CONNECTIONS)+MYNEWT_VAL(BLE_ROLE_BROADCASTER)+MYNEWT_VAL(BLE_ROLE_OBSERVER);
#endif
    boot_risk_set(BootRisk::BleControllerInit);
    controller_owned=true;
    bool ok=checked(esp_bt_controller_init(&cfg),"BLE controller init");
    if(ok){
        boot_risk_set(BootRisk::BleControllerEnable);
        ok=checked(esp_bt_controller_enable(ESP_BT_MODE_BLE),"BLE controller enable");
    }
    if(ok){
        boot_risk_set(BootRisk::BleHostInit);
        ok=checked(esp_nimble_hci_init(),"NimBLE HCI init");hci_up=ok;
    }
    if(ok){
        ok=checked(esp_nimble_init(),"NimBLE host init");port_up=ok;
    }
    if(ok){
        ok=checked(ble_gap_event_listener_register(&monitor,monitor_cb,nullptr),"NimBLE GAP monitor");
        listener_up=ok;
    }
    if(ok){
        ble_hs_cfg.reset_cb=reset_cb;ble_hs_cfg.sync_cb=sync_cb;
        // Initialize the standard host identity store, but do not expose
        // any connectable service or authorize bonding in this checkpoint.
        ble_hs_cfg.sm_io_cap=BLE_HS_IO_NO_INPUT_OUTPUT;
        ble_hs_cfg.sm_bonding=0;ble_hs_cfg.sm_mitm=0;ble_hs_cfg.sm_sc=0;ble_hs_cfg.sm_sc_only=0;
        ble_store_config_init();
        ble_npl_event_init(&stop_event,marker,nullptr);event_up=true;
        exited=false;
        boot_risk_set(BootRisk::BleHostEnable);
        if(xTaskCreatePinnedToCore(host_task,"nimble",NIMBLE_HS_STACK_SIZE,nullptr,
                                 configMAX_PRIORITIES-4,nullptr,NIMBLE_CORE)!=pdPASS){
            exited=true;tw_memory::failed(MemoryOwner::Bluetooth);
            radio_note_failure(RadioFailure::LowMemory,"NimBLE host task");ok=false;
        }else if(!wait_for(ready)){
            radio_note_failure(RadioFailure::Driver,"NimBLE sync timeout");ok=false;
        }
    }
    boot_risk_set(BootRisk::None);
    if(!ok)ble_host_stop();
    return ok;
}
bool ble_host_scan_start(){
    if(!ble_host_ready()){radio_note_failure(RadioFailure::Driver,"NimBLE host not synchronized");return false;}
    if(ble_gap_disc_active()){scanning=true;return true;}
    struct ble_gap_disc_params params{};
    params.itvl=0x50;params.window=0x30;params.passive=1;params.filter_duplicates=0;
    const int rc=ble_gap_disc(own_type,BLE_HS_FOREVER,&params,gap_cb,nullptr);
    if(rc!=0){
        radio_note_failure(rc==BLE_HS_ENOMEM?RadioFailure::LowMemory:RadioFailure::Driver,"NimBLE scan start",rc);
        return false;
    }
    scanning=true;return true;
}
bool ble_host_scan_stop(){
    if(!ble_host_ready()){scanning=false;return true;}
    if(ble_gap_disc_active()){
        const int rc=ble_gap_disc_cancel();
        if(rc!=0&&rc!=BLE_HS_EALREADY)return checked(rc,"NimBLE scan stop");
    }
    scanning=false;return true;
}
bool ble_host_address(uint8_t a[6]){
    if(!a||!ble_host_ready())return false;
    uint8_t raw[6]{};
    if(ble_hs_id_copy_addr(own_type.load()&1,raw,nullptr)!=0)return false;
    for(unsigned i=0;i<6;++i)a[i]=raw[5-i];
    return true;
}
uint8_t ble_host_address_type(){return own_type.load();}
unsigned ble_host_connections(){return connections.load();}
bool ble_host_advertise(const uint8_t* data,uint8_t length,uint16_t interval_ms,uint32_t duration_ms){
    if(!ble_host_ready()||!data||!length||length>31||!duration_ms||ble_gap_adv_active())return false;
    struct ble_gap_adv_params p{};
    p.conn_mode=BLE_GAP_CONN_MODE_NON;p.disc_mode=BLE_GAP_DISC_MODE_NON;
    p.itvl_min=p.itvl_max=uint16_t(uint32_t(interval_ms)*8/5);
    return checked(ble_gap_adv_set_data(data,length),"NimBLE advertising data") &&
        checked(ble_gap_adv_start(own_type,nullptr,duration_ms,&p,nullptr,nullptr),"NimBLE advertising start");
}
bool ble_host_advertising(){return ble_host_ready()&&ble_gap_adv_active();}
bool ble_host_advertising_stop(){
    if(!ble_host_ready())return false;
    if(!ble_gap_adv_active())return true;
    const int rc=ble_gap_adv_stop();
    return rc==BLE_HS_EALREADY||checked(rc,"NimBLE advertising stop");
}
void ble_host_interval_sink(BleIntervalSink cb){interval_sink=cb;}
bool ble_host_link_authenticated(uint16_t handle){
    struct ble_gap_conn_desc desc{};
    return ble_host_ready()&&ble_gap_conn_find(handle,&desc)==0&&desc.sec_state.encrypted&&desc.sec_state.bonded&&desc.sec_state.key_size>=16;
}
bool ble_host_interval_update(const BleIntervalRequest& r){
    if(!ble_host_link_authenticated(r.handle))return false;
    struct ble_gap_upd_params p{};
    p.itvl_min=r.minimum;p.itvl_max=r.maximum;p.latency=r.latency;p.supervision_timeout=r.timeout;
    return checked(ble_gap_update_params(r.handle,&p),"NimBLE connection parameters");
}
#endif
