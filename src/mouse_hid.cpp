#include "tool_policy.h"
#include "mouse_hid.h"
#include "ble_power.h"
#include "bluetooth_manager.h"

#include <Arduino.h>
#include "radio_manager.h"
#include "mouse_startup_state.h"
#include "boot_recovery.h"
#include <esp_gap_ble_api.h>
#include <esp_gatts_api.h>
#include <esp_gatt_defs.h>
#include <atomic>
#include <cstring>

// HID report descriptor for a 3-button mouse with a scroll wheel.
// Input report (ID 1) is 4 bytes: [buttons, dx, dy, wheel].
static const uint8_t HID_REPORT_MAP[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x02,        // Usage (Mouse)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x05, 0x09,        //     Usage Page (Button)
    0x19, 0x01,        //     Usage Minimum (Button 1)
    0x29, 0x03,        //     Usage Maximum (Button 3)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x95, 0x03,        //     Report Count (3)
    0x75, 0x01,        //     Report Size (1)
    0x81, 0x02,        //     Input (Data,Var,Abs)  ; 3 button bits
    0x95, 0x01,        //     Report Count (1)
    0x75, 0x05,        //     Report Size (5)
    0x81, 0x03,        //     Input (Const,Var,Abs) ; 5-bit padding
    0x05, 0x01,        //     Usage Page (Generic Desktop)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x09, 0x38,        //     Usage (Wheel)
    0x15, 0x81,        //     Logical Minimum (-127)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x03,        //     Report Count (3)
    0x81, 0x06,        //     Input (Data,Var,Rel) ; X, Y, Wheel
    0xC0,              //   End Collection
    0xC0,              // End Collection
};

// Use the IDF's checked, asynchronous attribute-table API, rather than the
// Arduino BLE HID constructor (unchecked allocations, blocking semaphores,
// and server objects that never got reclaimed by the old Stop path).
namespace {
enum State : uint8_t { Idle, Starting, Ready, Failed, Stopping };
std::atomic<State> state{Idle};
std::atomic<bool> connected{false}, encrypted{false}, subscribed{false};
std::atomic<uint16_t> connection{0}, input_handle{0};
std::atomic<esp_gatt_if_t> interface_id{ESP_GATT_IF_NONE};
uint32_t started_at=0, stopped_at=0;
BleAdvertising advertising;
std::atomic<BleAdvertising::Event> adv_event{BleAdvertising::NoEvent};
bool idle_requested=false;
uint32_t past_failures=0,past_reductions=0;
MouseStartupState startup; // BT callback task only, reset before registration
constexpr uint16_t app_id=0x1812;
constexpr uint16_t service=0x2800, declaration=0x2803, ccc=0x2902, reference=0x2908;
constexpr uint16_t hid_uuid=0x1812, dis_uuid=0x180a, bas_uuid=0x180f;
constexpr uint16_t info_uuid=0x2a4a, map_uuid=0x2a4b, control_uuid=0x2a4c, report_uuid=0x2a4d;
constexpr uint16_t pnp_uuid=0x2a50, manufacturer_uuid=0x2a29, battery_uuid=0x2a19;
constexpr uint8_t read_prop=ESP_GATT_CHAR_PROP_BIT_READ;
constexpr uint8_t write_prop=ESP_GATT_CHAR_PROP_BIT_WRITE_NR;
constexpr uint8_t notify_prop=ESP_GATT_CHAR_PROP_BIT_READ|ESP_GATT_CHAR_PROP_BIT_NOTIFY;
constexpr uint8_t info[]={0x11,0x01,0x00,0x02}, control[]={0}, report[]={0,0,0,0};
constexpr uint8_t report_ref[]={1,1}, ccc_value[]={0,0}, pnp[]={2,0x3a,0x30,0x12,0x18,1,0};
constexpr uint8_t manufacturer[]={'L','i','l','y','G','o'}, battery[]={100};
#define ATTR(uuid,perm,value) {{ESP_GATT_AUTO_RSP},{ESP_UUID_LEN_16,(uint8_t*)&uuid,perm,sizeof(value),sizeof(value),(uint8_t*)&value}}
#define DECL(prop) ATTR(declaration,ESP_GATT_PERM_READ,prop)
enum {HidService,HidInfoDecl,HidInfo,MapDecl,Map,ControlDecl,Control,ReportDecl,Report,ReportCCC,ReportRef,HidCount};
static const esp_gatts_attr_db_t hid_db[]={
    ATTR(service,ESP_GATT_PERM_READ,hid_uuid),
    DECL(read_prop), ATTR(info_uuid,ESP_GATT_PERM_READ,info),
    DECL(read_prop), ATTR(map_uuid,ESP_GATT_PERM_READ_ENCRYPTED,HID_REPORT_MAP),
    DECL(write_prop), ATTR(control_uuid,ESP_GATT_PERM_WRITE_ENCRYPTED,control),
    DECL(notify_prop), ATTR(report_uuid,ESP_GATT_PERM_READ_ENCRYPTED,report),
    ATTR(ccc,ESP_GATT_PERM_READ_ENCRYPTED|ESP_GATT_PERM_WRITE_ENCRYPTED,ccc_value),
    ATTR(reference,ESP_GATT_PERM_READ,report_ref)
};
static const esp_gatts_attr_db_t dis_db[]={
    ATTR(service,ESP_GATT_PERM_READ,dis_uuid),
    DECL(read_prop), ATTR(pnp_uuid,ESP_GATT_PERM_READ,pnp),
    DECL(read_prop), ATTR(manufacturer_uuid,ESP_GATT_PERM_READ,manufacturer)
};
static const esp_gatts_attr_db_t bas_db[]={
    ATTR(service,ESP_GATT_PERM_READ,bas_uuid),
    DECL(notify_prop), ATTR(battery_uuid,ESP_GATT_PERM_READ,battery),
    ATTR(ccc,ESP_GATT_PERM_READ|ESP_GATT_PERM_WRITE,ccc_value)
};
#undef DECL
#undef ATTR
uint16_t report_ccc=0;
unsigned service_index=0;
static esp_ble_adv_params_t adv_params{};
static uint8_t adv_data[]={2,0x01,0x06,3,0x03,0x12,0x18,3,0x19,0xc2,0x03,
                           14,0x09,'T','-','W','a','t','c','h',' ','M','o','u','s','e'};
bool active(){auto s=state.load();return s==Starting||s==Ready;}
void fail(const char* stage,int32_t error){
    State expected=Starting;
    if(!state.compare_exchange_strong(expected,Failed)){
        expected=Ready;
        if(!state.compare_exchange_strong(expected,Failed))return;
    }
    radio_note_failure(error==ESP_ERR_NO_MEM?RadioFailure::LowMemory:RadioFailure::Driver,stage,error);
}
bool checked(const char* stage,esp_err_t result){
    if(result==ESP_OK)return true;
    fail(stage,result);return false;
}
void advertise(){
    if(active() && startup.request_advertising())
        checked("Mouse advertise",esp_ble_gap_start_advertising(&adv_params));
}
void gap_event(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t* p){
    if(!active())return;
    switch(event){
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:
        if(p->adv_data_raw_cmpl.status!=ESP_BT_STATUS_SUCCESS){fail("Mouse advertising data",p->adv_data_raw_cmpl.status);break;}
        startup.payload=true;advertise();break;
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
        if(p->adv_start_cmpl.status!=ESP_BT_STATUS_SUCCESS){
            if(state==Starting)fail("Mouse advertising start",p->adv_start_cmpl.status);
            else if(!connected)adv_event=BleAdvertising::Error;
            break;
        }
        if(!connected)adv_event=BleAdvertising::Started;
        {State expected=Starting;if(state.compare_exchange_strong(expected,Ready))boot_risk_set(BootRisk::None);}break;
    case ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT:
        if(!connected)adv_event=p->adv_stop_cmpl.status==ESP_BT_STATUS_SUCCESS?
            BleAdvertising::Stopped:BleAdvertising::Error;
        break;
    case ESP_GAP_BLE_SEC_REQ_EVT:
        checked("Mouse security response",esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr,true));break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        encrypted=p->ble_security.auth_cmpl.success;break;
    default:break;
    }
}
void next_table(esp_gatt_if_t iface){
    if(service_index==0)checked("Mouse HID table",esp_ble_gatts_create_attr_tab(hid_db,iface,HidCount,0));
    else if(service_index==1)checked("Mouse device info table",esp_ble_gatts_create_attr_tab(dis_db,iface,sizeof(dis_db)/sizeof(*dis_db),1));
    else if(service_index==2)checked("Mouse battery table",esp_ble_gatts_create_attr_tab(bas_db,iface,sizeof(bas_db)/sizeof(*bas_db),2));
    else {startup.services=true;advertise();}
}
void gatts_event(esp_gatts_cb_event_t event,esp_gatt_if_t iface,esp_ble_gatts_cb_param_t* p){
    if(!active())return;
    switch(event){
    case ESP_GATTS_REG_EVT:
        if(p->reg.status!=ESP_GATT_OK){fail("Mouse GATT registration",p->reg.status);break;}
        interface_id=iface;next_table(iface);break;
    case ESP_GATTS_CREAT_ATTR_TAB_EVT:{
        const auto& table=p->add_attr_tab;
        unsigned count=service_index==0?HidCount:service_index==1?sizeof(dis_db)/sizeof(*dis_db):sizeof(bas_db)/sizeof(*bas_db);
        if(service_index>2 || table.status!=ESP_GATT_OK || table.num_handle!=count){fail("Mouse GATT attributes",table.status);break;}
        if(service_index==0){input_handle=table.handles[Report];report_ccc=table.handles[ReportCCC];}
        checked("Mouse GATT service",esp_ble_gatts_start_service(table.handles[0]));break;}
    case ESP_GATTS_START_EVT:
        if(p->start.status!=ESP_GATT_OK){fail("Mouse service start",p->start.status);break;}
        ++service_index;next_table(iface);break;
    case ESP_GATTS_CONNECT_EVT:
        connection=p->connect.conn_id;encrypted=false;subscribed=false;connected=true;
        adv_event=BleAdvertising::Linked;
        checked("Mouse link encryption",esp_ble_set_encryption(p->connect.remote_bda,ESP_BLE_SEC_ENCRYPT_NO_MITM));
        break;
    case ESP_GATTS_DISCONNECT_EVT:
        connected=false;encrypted=false;subscribed=false;
        adv_event=BleAdvertising::Disconnected;break;
    case ESP_GATTS_WRITE_EVT:
        if(!p->write.is_prep && p->write.handle==report_ccc && p->write.len==2){
            // The CCC requires encryption; successful writes also cover
            // bonded reconnects that do not send a new AUTH_CMPL event.
            subscribed=(p->write.value[0]&1)!=0;
            if(subscribed)encrypted=true;
        }
        break;
    default:break;
    }
}
int8_t clamp8(int v){return v>127?127:v< -127?-127:int8_t(v);}
void send_report(uint8_t buttons,int8_t dx,int8_t dy,int8_t wheel){
    if(state!=Ready || !connected || !encrypted || !subscribed)return;
    uint8_t data[]={buttons,uint8_t(dx),uint8_t(dy),uint8_t(wheel)};
    // A transient disconnect/congested queue just drops a movement report.
    esp_ble_gatts_send_indicate(interface_id,connection,input_handle,sizeof(data),data,false);
}
void finish_stop(){
    if(ble_exclusive_release()){
        boot_risk_set(BootRisk::None);
        state=Idle;connected=false;encrypted=false;subscribed=false;
        interface_id=ESP_GATT_IF_NONE;input_handle=0;
    }
}
}
bool mouse_hid_start(){
    if(!tool_policy_enabled("Mouse"))return false;
    if(!ble_legacy_gatt_available()){
        radio_note_failure(RadioFailure::Driver,"NimBLE Mouse migration pending");return false;
    }
    if(active())return true;
    if(state!=Idle){radio_note_failure(RadioFailure::Busy,"Mouse stopping");return false;}
    radio_clear_failure();
    if(!ble_exclusive_acquire())return false;
    connected=false;encrypted=false;subscribed=false;
    interface_id=ESP_GATT_IF_NONE;input_handle=0;report_ccc=0;
    past_failures+=advertising.failures;
    past_reductions+=advertising.reductions;
    advertising={};idle_requested=false;adv_event=BleAdvertising::NoEvent;
    startup={};service_index=0;started_at=millis();
    state=Starting;
    boot_risk_set(BootRisk::MouseGatt);
    adv_params={};
    adv_params.adv_int_min=0x20;adv_params.adv_int_max=0x40;
    adv_params.adv_type=ADV_TYPE_IND;adv_params.own_addr_type=BLE_ADDR_TYPE_PUBLIC;
    adv_params.channel_map=ADV_CHNL_ALL;adv_params.adv_filter_policy=ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
    uint8_t auth=ESP_LE_AUTH_REQ_SC_BOND, io=ESP_IO_CAP_NONE, key_size=16;
    uint8_t keys=ESP_BLE_ENC_KEY_MASK|ESP_BLE_ID_KEY_MASK;
    if(!checked("Mouse GAP callback",esp_ble_gap_register_callback(gap_event)) ||
       !checked("Mouse GATT callback",esp_ble_gatts_register_callback(gatts_event)) ||
       !checked("Mouse security mode",esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE,&auth,sizeof(auth))) ||
       !checked("Mouse IO capability",esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE,&io,sizeof(io))) ||
       !checked("Mouse key size",esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE,&key_size,sizeof(key_size))) ||
       !checked("Mouse init keys",esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY,&keys,sizeof(keys))) ||
       !checked("Mouse response keys",esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY,&keys,sizeof(keys))) ||
       !checked("Mouse name",esp_ble_gap_set_device_name("T-Watch Mouse")) ||
       !checked("Mouse advertising payload",esp_ble_gap_config_adv_data_raw(adv_data,sizeof(adv_data))) ||
       !checked("Mouse app register",esp_ble_gatts_app_register(app_id))){
        mouse_hid_stop();return false;
    }
    return true; // queued, not yet discoverable
}
void mouse_hid_stop(){
    if(!ble_legacy_gatt_available())return;
    if(state==Idle)return;
    state=Stopping;stopped_at=millis();
    esp_ble_gap_stop_advertising();
    finish_stop(); // stack deinit reclaims all attribute tables, including failure paths
}
bool mouse_hid_linked(){return connected;}
void mouse_hid_idle(bool idle){idle_requested=idle && state==Ready && !connected;}
bool mouse_hid_slow_advertising(){return state==Ready && !connected && advertising.slow;}
uint32_t mouse_hid_slow_entries(){return past_reductions+advertising.reductions;}
uint32_t mouse_hid_power_failures(){return past_failures+advertising.failures;}
void mouse_hid_tick(){
    if(!ble_legacy_gatt_available())return;
    if(state==Ready){
        auto event=adv_event.exchange(BleAdvertising::NoEvent);
        if(connected)event=BleAdvertising::Linked;
        else if(advertising.linked)event=BleAdvertising::Disconnected;
        if(event==BleAdvertising::Disconnected || event==BleAdvertising::Linked)idle_requested=false;
        const auto action=advertising.step(millis(),idle_requested,event);
        // Never restart the stack to change a profile. A connection wins
        // even if it arrives between a stop request and its completion.
        if(action!=BleAdvertising::None && !connected && radio_mode_allows(RadioKind::Bluetooth)){
            esp_err_t result=ESP_OK;
            if(action==BleAdvertising::Stop)result=esp_ble_gap_stop_advertising();
            else if(action==BleAdvertising::Fast || action==BleAdvertising::Slow){
                const bool slow=action==BleAdvertising::Slow;
                adv_params.adv_int_min=slow?800:0x20;
                adv_params.adv_int_max=slow?960:0x40;
                result=esp_ble_gap_start_advertising(&adv_params);
            }else if(action==BleAdvertising::Abort)fail("Mouse advertising recovery",ESP_FAIL);
            if(result!=ESP_OK){
                auto empty=BleAdvertising::NoEvent;
                adv_event.compare_exchange_strong(empty,BleAdvertising::Error);
            }
        }
    }
    if(state==Starting && startup.timed_out(millis(),started_at))fail("Mouse startup timeout",ESP_ERR_TIMEOUT);
    if(state==Failed)mouse_hid_stop();
    if(state==Stopping && uint32_t(millis()-stopped_at)>=1000){
        stopped_at=millis();finish_stop();
    }
}
bool mouse_hid_is_running(){return state!=Idle;}
bool mouse_hid_is_starting(){return state==Starting;}
bool mouse_hid_is_stopping(){return state==Stopping||state==Failed;}
bool mouse_hid_is_connected(){return state==Ready && connected && encrypted && subscribed;}
void mouse_hid_move(int dx,int dy){if(ble_legacy_gatt_available())send_report(0,clamp8(dx),clamp8(dy),0);}
void mouse_hid_scroll(int wheel){if(ble_legacy_gatt_available())send_report(0,0,0,clamp8(wheel));}
void mouse_hid_click(uint8_t buttons){if(ble_legacy_gatt_available()){send_report(buttons,0,0,0);delay(20);send_report(0,0,0,0);}}
