#include "tool_policy.h"
#include "mouse_hid.h"
#include "ble_power.h"
#include "bluetooth_manager.h"
#include "radio_manager.h"
#include "boot_recovery.h"
#include "status_cache.h"
#include <Arduino.h>
#include <atomic>
#include <cstring>
#ifdef TWATCH_SIMULATOR
#include "hardware.hpp"
#else
#include <nimconfig.h>
extern "C" {
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/services/gap/include/services/gap/ble_svc_gap.h"
#include "nimble/nimble/host/services/gatt/include/services/gatt/ble_svc_gatt.h"
}
#endif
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

namespace {
constexpr auto owner=BleOwner::Mouse;
enum class State:uint8_t { Idle, Starting, Ready, Stopping };
std::atomic<State> state{State::Idle};
std::atomic<bool> connected{false},encrypted{false},subscribed{false},security_pending{false},disconnect_pending{false},hid_suspended{false};
std::atomic<uint16_t> connection{0xffff};
std::atomic<uint32_t> connected_at{0};
std::atomic<bool> stopping_adv{false};
std::atomic<BleAdvertising::Event> adv_event{BleAdvertising::NoEvent};
BleAdvertising advertising;
bool idle_requested=false,click_pending=false;
uint32_t release_at=0,past_failures=0,past_reductions=0;
std::atomic<uint8_t> battery_level{100};
int8_t clamp8(int v){return v>127?127:v< -127?-127:int8_t(v);}
void clear_link(){
    connected=encrypted=subscribed=security_pending=disconnect_pending=hid_suspended=false;
    connection=0xffff;
}
void note(const char* stage,int rc){radio_note_failure(RadioFailure::Driver,stage,rc);}
#ifndef TWATCH_SIMULATOR
uint16_t input_handle=0,battery_handle=0;
static const ble_uuid16_t hid=BLE_UUID16_INIT(0x1812),dis=BLE_UUID16_INIT(0x180a),bas=BLE_UUID16_INIT(0x180f);
static const ble_uuid16_t info_id=BLE_UUID16_INIT(0x2a4a),map_id=BLE_UUID16_INIT(0x2a4b),control_id=BLE_UUID16_INIT(0x2a4c),report_id=BLE_UUID16_INIT(0x2a4d);
static const ble_uuid16_t ref_id=BLE_UUID16_INIT(0x2908),pnp_id=BLE_UUID16_INIT(0x2a50),manufacturer_id=BLE_UUID16_INIT(0x2a29),battery_id=BLE_UUID16_INIT(0x2a19);
static constexpr uint8_t info[]={0x11,0x01,0,0x02},report_ref[]={1,1},pnp[]={2,0x3a,0x30,0x12,0x18,1,0};
static constexpr uint8_t manufacturer[]={'L','i','l','y','G','o'},zero_report[]={0,0,0,0};
static constexpr uint8_t adv_data[]={2,1,6,3,3,0x12,0x18,3,0x19,0xc2,0x03,
    14,9,'T','-','W','a','t','c','h',' ','M','o','u','s','e'};
ble_gatt_chr_def hid_chars[5]{},dis_chars[3]{},bas_chars[2]{};
ble_gatt_dsc_def report_desc[2]{};
ble_gatt_svc_def services[4]{};
int access(uint16_t,uint16_t,struct ble_gatt_access_ctxt* ctxt,void*){
    if(ctxt->op==BLE_GATT_ACCESS_OP_READ_DSC){
        return os_mbuf_append(ctxt->om,report_ref,sizeof(report_ref))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    if(ctxt->op==BLE_GATT_ACCESS_OP_WRITE_CHR){
        if(ble_uuid_cmp(ctxt->chr->uuid,&control_id.u))return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
        uint8_t v=0;uint16_t length=0;
        if(ble_hs_mbuf_to_flat(ctxt->om,&v,1,&length)||length!=1||v>1)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        hid_suspended=(v==0);return 0;
    }
    if(ctxt->op!=BLE_GATT_ACCESS_OP_READ_CHR)return BLE_ATT_ERR_READ_NOT_PERMITTED;
    const auto* uuid=ctxt->chr->uuid;
    const uint8_t* data=nullptr;uint16_t size=0;
    uint8_t batt=battery_level.load();
    if(!ble_uuid_cmp(uuid,&info_id.u)){data=info;size=sizeof(info);}
    else if(!ble_uuid_cmp(uuid,&map_id.u)){data=HID_REPORT_MAP;size=sizeof(HID_REPORT_MAP);}
    else if(!ble_uuid_cmp(uuid,&report_id.u)){data=zero_report;size=sizeof(zero_report);}
    else if(!ble_uuid_cmp(uuid,&manufacturer_id.u)){data=manufacturer;size=sizeof(manufacturer);}
    else if(!ble_uuid_cmp(uuid,&pnp_id.u)){data=pnp;size=sizeof(pnp);}
    else if(!ble_uuid_cmp(uuid,&battery_id.u)){data=&batt;size=1;}
    else return BLE_ATT_ERR_READ_NOT_PERMITTED;
    return os_mbuf_append(ctxt->om,data,size)?BLE_ATT_ERR_INSUFFICIENT_RES:0;
}
void characteristic(ble_gatt_chr_def& c,const ble_uuid16_t& uuid,uint16_t flags,uint8_t key=0){
    c={};c.uuid=&uuid.u;c.access_cb=access;c.flags=flags;c.min_key_size=key;
}
void service(ble_gatt_svc_def& s,const ble_uuid16_t& uuid,ble_gatt_chr_def* chars){
    s={};s.type=BLE_GATT_SVC_TYPE_PRIMARY;s.uuid=&uuid.u;s.characteristics=chars;
}
bool check(int rc,const char* stage){if(!rc)return true;note(stage,rc);return false;}
bool setup_mouse_gatt(){
    if(!check(ble_gatts_reset(),"Mouse GATT reset"))return false;
    ble_svc_gap_init();ble_svc_gatt_init();
    if(!check(ble_svc_gap_device_name_set("T-Watch Mouse"),"Mouse GAP name")||
       !check(ble_svc_gap_device_appearance_set(0x03c2),"Mouse GAP appearance"))return false;
    ble_hs_cfg.sm_io_cap=BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_sc=1;ble_hs_cfg.sm_bonding=1;ble_hs_cfg.sm_mitm=0;
    ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    characteristic(hid_chars[0],info_id,BLE_GATT_CHR_F_READ);
    characteristic(hid_chars[1],map_id,BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_READ_ENC,16);
    characteristic(hid_chars[2],control_id,BLE_GATT_CHR_F_WRITE_NO_RSP|BLE_GATT_CHR_F_WRITE_ENC,16);
    characteristic(hid_chars[3],report_id,BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_READ_ENC|BLE_GATT_CHR_F_NOTIFY,16);
    report_desc[0]={};report_desc[0].uuid=&ref_id.u;report_desc[0].att_flags=BLE_ATT_F_READ;report_desc[0].access_cb=access;
    hid_chars[3].descriptors=report_desc;hid_chars[3].val_handle=&input_handle;
    characteristic(dis_chars[0],pnp_id,BLE_GATT_CHR_F_READ);
    characteristic(dis_chars[1],manufacturer_id,BLE_GATT_CHR_F_READ);
    characteristic(bas_chars[0],battery_id,BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_NOTIFY);
    bas_chars[0].val_handle=&battery_handle;
    service(services[0],hid,hid_chars);service(services[1],dis,dis_chars);service(services[2],bas,bas_chars);
    input_handle=battery_handle=0;
    return check(ble_gatts_count_cfg(services),"Mouse GATT count")&&
           check(ble_gatts_add_svcs(services),"Mouse GATT add")&&
           check(ble_gatts_start(),"Mouse GATT start")&&input_handle!=0&&
           check(ble_gap_adv_set_data(adv_data,sizeof(adv_data)),"Mouse advertising data");
}
bool secure(uint16_t h){
    struct ble_gap_conn_desc d{};
    return ble_gap_conn_find(h,&d)==0&&d.sec_state.encrypted&&d.sec_state.key_size>=16;
}
int gap(struct ble_gap_event* ev,void*){
    if(ev->type==BLE_GAP_EVENT_CONNECT){
        if(ev->connect.status){adv_event=BleAdvertising::Disconnected;return 0;}
        const uint16_t h=ev->connect.conn_handle;
        if(state==State::Stopping||connected){ble_gap_terminate(h,BLE_ERR_REM_USER_CONN_TERM);return 0;}
        connection=h;encrypted=subscribed=hid_suspended=false;connected_at=millis();connected=true;security_pending=true;
        adv_event=BleAdvertising::Linked;
    }else if(ev->type==BLE_GAP_EVENT_DISCONNECT){
        if(ev->disconnect.conn.conn_handle==connection){clear_link();adv_event=BleAdvertising::Disconnected;}
    }else if(ev->type==BLE_GAP_EVENT_ENC_CHANGE&&ev->enc_change.conn_handle==connection){
        encrypted=ev->enc_change.status==0&&secure(connection);
        if(!encrypted)disconnect_pending=true;
    }else if(ev->type==BLE_GAP_EVENT_SUBSCRIBE&&ev->subscribe.conn_handle==connection&&ev->subscribe.attr_handle==input_handle){
        subscribed=ev->subscribe.cur_notify!=0;encrypted=secure(connection);
    }else if(ev->type==BLE_GAP_EVENT_ADV_COMPLETE&&!connected&&!stopping_adv&&state==State::Ready){
        adv_event=BleAdvertising::Disconnected;
    }else if(ev->type==BLE_GAP_EVENT_REPEAT_PAIRING){
        // Preserve an existing bond; a peer cannot force deletion/re-pairing.
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    return 0;
}
bool adv_start(bool slow){
    if(connected||ble_gap_adv_active())return false;
    struct ble_gap_adv_params p{};
    p.conn_mode=BLE_GAP_CONN_MODE_UND;p.disc_mode=BLE_GAP_DISC_MODE_GEN;
    p.itvl_min=slow?800:0x20;p.itvl_max=slow?960:0x40;
    return check(ble_gap_adv_start(ble_host_address_type(),nullptr,BLE_HS_FOREVER,&p,gap,nullptr),"Mouse advertising start");
}
bool adv_stop(){
    if(!ble_gap_adv_active())return true;
    stopping_adv=true;const auto rc=ble_gap_adv_stop();stopping_adv=false;return rc==BLE_HS_EALREADY||check(rc,"Mouse advertising stop");
}
void sync_link(){
    if(security_pending.exchange(false)&&connected){
        const auto h=connection.load();
        if(secure(h))encrypted=true;
        else{
            const auto rc=ble_gap_security_initiate(h);
            if(rc&&rc!=BLE_HS_EALREADY&&rc!=BLE_HS_EBUSY){note("Mouse pairing",rc);disconnect_pending=true;}
        }
    }
    if(connected&&!encrypted&&millis()-connected_at>=30000)disconnect_pending=true;
    if(disconnect_pending.exchange(false)&&connected){
        const int rc=ble_gap_terminate(connection,BLE_ERR_REM_USER_CONN_TERM);
        if(rc&&rc!=BLE_HS_ENOTCONN)disconnect_pending=true;
    }
}
bool publish(uint8_t buttons,int8_t dx,int8_t dy,int8_t wheel){
    const auto h=connection.load();
    if(!secure(h)||!input_handle)return false;
    const uint8_t data[]={buttons,uint8_t(dx),uint8_t(dy),uint8_t(wheel)};
    auto* om=ble_hs_mbuf_from_flat(data,sizeof(data));
    return om&&ble_gatts_notify_custom(h,input_handle,om)==0;
}
#else
bool setup_mouse_gatt(){return true;}
bool adv_start(bool){return !connected;}
bool adv_stop(){return true;}
void sync_link(){
    const bool live=sim::hardware.mouse_connected;
    if(connected!=live){
        connected=encrypted=subscribed=live;connection=live?1:0xffff;
        ble_host_sim_set_connections(live?1:0);
        adv_event=live?BleAdvertising::Linked:BleAdvertising::Disconnected;
    }
}
bool publish(uint8_t,int8_t,int8_t,int8_t){return sim::hardware.mouse_connected;}
#endif
bool send_report(uint8_t buttons,int8_t dx,int8_t dy,int8_t wheel){
    RadioTransition lock;
    return lock&&state==State::Ready&&ble_exclusive_owner()==owner&&
        ble_host_ready()&&mouse_hid_is_connected()&&!hid_suspended&&publish(buttons,dx,dy,wheel);
}
void finish_stop(){
    if(ble_exclusive_owner()!=owner||ble_exclusive_release(owner)){
        state=State::Idle;clear_link();click_pending=false;boot_risk_set(BootRisk::None);
    }
}
}
bool mouse_hid_start(){
    if(!tool_policy_enabled("Mouse"))return false;
    if(state==State::Ready)return true;
    if(state!=State::Idle)return false;
    RadioTransition lock;if(!lock)return false;
    radio_clear_failure();
    if(!ble_exclusive_acquire(owner))return false;
    clear_link();state=State::Starting;boot_risk_set(BootRisk::MouseGatt);
    past_failures+=advertising.failures;past_reductions+=advertising.reductions;
    advertising={};idle_requested=click_pending=false;adv_event=BleAdvertising::NoEvent;
    if(!setup_mouse_gatt()||!adv_start(false)){
        ++advertising.failures;state=State::Stopping;finish_stop();return false;
    }
    advertising.active=true;state=State::Ready;boot_risk_set(BootRisk::None);return true;
}
void mouse_hid_stop(){
    if(state==State::Idle)return;
    // Try to release a pressed button while the encrypted subscription lives.
    if(click_pending)send_report(0,0,0,0);
    state=State::Stopping;finish_stop();
}
bool mouse_hid_linked(){
#ifdef TWATCH_SIMULATOR
    return state==State::Ready&&sim::hardware.mouse_connected;
#else
    return connected;
#endif
}
void mouse_hid_idle(bool idle){idle_requested=idle&&state==State::Ready&&!mouse_hid_linked();}
bool mouse_hid_slow_advertising(){return state==State::Ready&&!mouse_hid_linked()&&advertising.slow;}
uint32_t mouse_hid_slow_entries(){return past_reductions+advertising.reductions;}
uint32_t mouse_hid_power_failures(){return past_failures+advertising.failures;}
void mouse_hid_tick(){
    if(state==State::Idle)return;
    if(state==State::Stopping){
        // The manager retries an incomplete stop on its own. Never allow
        // a stale owner to affect a new tool.
        if(ble_exclusive_owner()!=owner){state=State::Idle;clear_link();click_pending=false;boot_risk_set(BootRisk::None);}
        return;
    }
    if(ble_exclusive_owner()!=owner||!ble_host_ready()||!radio_mode_allows(RadioKind::Bluetooth)){
        mouse_hid_stop();return;
    }
    RadioTransition lock;if(!lock)return;
    const int pct=status_cache_battery_percent();
    if(pct>=0&&pct<=100&&battery_level.exchange(uint8_t(pct))!=pct){
#ifndef TWATCH_SIMULATOR
        if(connected&&encrypted&&battery_handle)ble_gatts_chr_updated(battery_handle);
#endif
    }
    sync_link();
    const auto now=millis();
    auto event=adv_event.exchange(BleAdvertising::NoEvent);
    if(connected&&!advertising.linked)event=BleAdvertising::Linked;
    if(!connected&&advertising.linked)event=BleAdvertising::Disconnected;
    if(event==BleAdvertising::Disconnected||event==BleAdvertising::Linked){
        idle_requested=false;click_pending=false;
    }
    if(click_pending&&int32_t(now-release_at)>=0){
        if(!mouse_hid_linked()||send_report(0,0,0,0))click_pending=false;
        else release_at=now+20;
    }
    const auto action=advertising.step(now,idle_requested,event);
    if(action==BleAdvertising::None||connected)return;
    bool ok=false;
    if(action==BleAdvertising::Stop)ok=adv_stop();
    else if(action==BleAdvertising::Fast||action==BleAdvertising::Slow)ok=adv_start(action==BleAdvertising::Slow);
    else if(action==BleAdvertising::Abort){mouse_hid_stop();return;}
    auto empty=BleAdvertising::NoEvent;
    adv_event.compare_exchange_strong(empty,ok?(action==BleAdvertising::Stop?BleAdvertising::Stopped:BleAdvertising::Started):BleAdvertising::Error);
}
bool mouse_hid_is_running(){return state!=State::Idle;}
bool mouse_hid_is_starting(){return state==State::Starting;}
bool mouse_hid_is_stopping(){return state==State::Stopping;}
bool mouse_hid_is_connected(){
#ifdef TWATCH_SIMULATOR
    return mouse_hid_linked();
#else
    return state==State::Ready&&connected&&encrypted&&subscribed;
#endif
}
void mouse_hid_move(int dx,int dy){if(!click_pending)send_report(0,clamp8(dx),clamp8(dy),0);}
void mouse_hid_scroll(int wheel){if(!click_pending)send_report(0,0,0,clamp8(wheel));}
void mouse_hid_click(uint8_t buttons){
    if(!click_pending&&send_report(buttons&7,0,0,0)){click_pending=true;release_at=millis()+20;}
}
