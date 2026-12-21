#include "ble_smart_link_gatt.h"
#include "bluetooth_manager.h"
#include "radio_manager.h"
#include "radio_control.h"
#include "tool_queue.h"
#include "boot_recovery.h"
#include <Arduino.h>
#include <atomic>
#include <cstring>
#ifndef TWATCH_SIMULATOR
#include <nimconfig.h>
extern "C" {
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/services/gap/include/services/gap/ble_svc_gap.h"
#include "nimble/nimble/host/services/gatt/include/services/gatt/ble_svc_gatt.h"
}
#endif

namespace {
constexpr auto owner=BleOwner::SmartLinkSetup;
constexpr uint16_t no_handle=0xffff;
constexpr uint32_t discover_ms=60000,security_ms=30000,session_ms=120000;
enum class EventKind:uint8_t { Connect, Compare, Encryption, Disconnect, AdvEnd, Unsupported };
struct Event {EventKind kind;uint16_t handle;uint32_t value;};
ToolQueue<Event> events;
std::atomic<bool> accepting{false},authorized{false},overflow{false};
std::atomic<uint16_t> live{no_handle};
std::atomic<uint32_t> access_deadline{0};
SmartGattState state=SmartGattState::Idle;
SmartGattEnd reason=SmartGattEnd::None;
uint32_t generation=0,number=0,deadline=0,retry_release_at=0;
uint16_t handle=no_handle;
bool comparison_accepted=false,security_seen=false,releasing=false,context_valid=false;

bool expired(uint32_t now,uint32_t until){return int32_t(now-until)>=0;}
void post(EventKind kind,uint16_t h=no_handle,uint32_t value=0){
    if(!events.send({kind,h,value})){overflow=true;authorized=false;}
}
void new_connection(uint16_t h){
    if(h==no_handle)return;
    bool expected=true;
    if(!accepting.compare_exchange_strong(expected,false))return;
    live=h;post(EventKind::Connect,h);
}
void disconnected(uint16_t h){
    uint16_t expected=h;
    if(live.compare_exchange_strong(expected,no_handle)){
        authorized=false;post(EventKind::Disconnect,h);
    }
}
bool current(uint16_t h){return h!=no_handle&&h==live.load();}
bool check(int rc,const char* where){
    if(!rc)return true;
    radio_note_failure(RadioFailure::Driver,where,rc);return false;
}

#ifndef TWATCH_SIMULATOR
// One UUID family. The first byte is the changing least-significant octet.
#define SMART_UUID(id) BLE_UUID128_INIT(id,0xe4,0xa7,0xfa,0xd3,0x42,0x57,0x8c,0xe1,0x42,0xa9,0x53,0xa6,0x76,0xc5,0xb2)
const ble_uuid128_t service_uuid=SMART_UUID(smart_link::service_id),
    capabilities_uuid=SMART_UUID(smart_link::capabilities_id),control_uuid=SMART_UUID(smart_link::control_id),
    rx_uuid=SMART_UUID(smart_link::rx_id),tx_uuid=SMART_UUID(smart_link::tx_id);
#undef SMART_UUID
ble_gatt_chr_def characteristics[5]{};
ble_gatt_svc_def services[2]{};

// Live security is checked again on every read. A successful security event
// alone is not access approval. Check the stored SC property once on UI
// confirmation; wipe the temporary key record immediately.
bool secure(uint16_t h,bool require_sc){
    struct ble_gap_conn_desc d{};
    if(!current(h)||ble_gap_conn_find(h,&d)||!d.sec_state.encrypted||
       !d.sec_state.authenticated||!d.sec_state.bonded||d.sec_state.key_size!=16)return false;
    if(!require_sc)return true;
    struct ble_store_key_sec key{};key.peer_addr=d.peer_id_addr;
    // The store uses identity (0/1), not resolved-address type (2/3).
    key.peer_addr.type&=1;
    struct ble_store_value_sec value{};
    const bool ok=ble_store_read_our_sec(&key,&value)==0&&value.sc&&value.authenticated&&
        value.key_size==16&&value.ltk_present;
    volatile uint8_t* bytes=reinterpret_cast<volatile uint8_t*>(&value);
    for(size_t i=0;i<sizeof(value);++i)bytes[i]=0;
    return ok;
}
int smart_access(uint16_t h,uint16_t,struct ble_gatt_access_ctxt* ctxt,void*){
    if(ctxt->op==BLE_GATT_ACCESS_OP_READ_CHR&&
       !ble_uuid_cmp(ctxt->chr->uuid,&capabilities_uuid.u)){
        uint8_t bytes[smart_link::capability_bytes]{};
        if(!smart_gatt_capabilities(h,bytes))return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        return os_mbuf_append(ctxt->om,bytes,sizeof(bytes))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    // The reserved control/data characteristics must not accept even a single
    // byte until the later transport stages define and authorize a session.
    return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
}
void characteristic(ble_gatt_chr_def& c,const ble_uuid128_t& uuid,uint16_t flags){
    c={};c.uuid=&uuid.u;c.flags=flags;c.min_key_size=16;c.access_cb=smart_access;
}
int gap_event(struct ble_gap_event* ev,void*){
    switch(ev->type){
        case BLE_GAP_EVENT_CONNECT:
            if(ev->connect.status){post(EventKind::AdvEnd);break;}
            if(!accepting){ble_gap_terminate(ev->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);break;}
            new_connection(ev->connect.conn_handle);
            if(!current(ev->connect.conn_handle))
                ble_gap_terminate(ev->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
            break;
        case BLE_GAP_EVENT_DISCONNECT:disconnected(ev->disconnect.conn.conn_handle);break;
        case BLE_GAP_EVENT_PASSKEY_ACTION:
            if(!current(ev->passkey.conn_handle))break;
            if(ev->passkey.params.action==BLE_SM_IOACT_NUMCMP&&ev->passkey.params.numcmp<=999999)
                post(EventKind::Compare,ev->passkey.conn_handle,ev->passkey.params.numcmp);
            else post(EventKind::Unsupported,ev->passkey.conn_handle);
            break;
        case BLE_GAP_EVENT_ENC_CHANGE:
            if(current(ev->enc_change.conn_handle)){
                // Revoke immediately on any security change, even if UI is busy.
                authorized=false;post(EventKind::Encryption,ev->enc_change.conn_handle,ev->enc_change.status);
            }
            break;
        case BLE_GAP_EVENT_ADV_COMPLETE:if(live==no_handle)post(EventKind::AdvEnd);break;
        case BLE_GAP_EVENT_REPEAT_PAIRING:
            // Never delete/replace a peer's stored bond silently.
            if(current(ev->repeat_pairing.conn_handle))post(EventKind::Unsupported,ev->repeat_pairing.conn_handle);
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        default:break;
    }
    return 0;
}
bool setup_gatt(){
    if(!check(ble_gatts_reset(),"Smart Link GATT reset"))return false;
    ble_svc_gap_init();ble_svc_gatt_init();
    if(!check(ble_svc_gap_device_name_set("CALLISTO"),"Smart Link GAP name"))return false;
    ble_hs_cfg.sm_io_cap=BLE_HS_IO_DISPLAY_YESNO;
    ble_hs_cfg.sm_bonding=1;ble_hs_cfg.sm_mitm=1;ble_hs_cfg.sm_sc=1;ble_hs_cfg.sm_sc_only=1;
    ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    characteristic(characteristics[0],capabilities_uuid,BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_READ_ENC|BLE_GATT_CHR_F_READ_AUTHEN);
    characteristic(characteristics[1],control_uuid,BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN|BLE_GATT_CHR_F_INDICATE);
    characteristic(characteristics[2],rx_uuid,BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN);
    characteristic(characteristics[3],tx_uuid,BLE_GATT_CHR_F_INDICATE);
    services[0]={};services[0].type=BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid=&service_uuid.u;services[0].characteristics=characteristics;
    return check(ble_gatts_count_cfg(services),"Smart Link GATT count")&&
        check(ble_gatts_add_svcs(services),"Smart Link GATT add")&&check(ble_gatts_start(),"Smart Link GATT start");
}
bool advertise(){
    // Flags and one complete 128-bit UUID fit a legacy packet; name in scan
    // response. No identity, account, location or other private payload.
    uint8_t data[21]={2,1,6,17,7,smart_link::service_id};
    memcpy(data+6,smart_link::uuid_tail,sizeof(smart_link::uuid_tail));
    constexpr uint8_t name[]={9,9,'C','A','L','L','I','S','T','O'};
    if(!check(ble_gap_adv_set_data(data,sizeof(data)),"Smart Link advertise data")||
       !check(ble_gap_adv_rsp_set_data(name,sizeof(name)),"Smart Link scan response"))return false;
    struct ble_gap_adv_params p{};p.conn_mode=BLE_GAP_CONN_MODE_UND;p.disc_mode=BLE_GAP_DISC_MODE_GEN;
    p.itvl_min=160;p.itvl_max=240; // 100-150 ms discovery only
    return check(ble_gap_adv_start(ble_host_address_type(),nullptr,discover_ms,&p,gap_event,nullptr),"Smart Link advertise");
}
bool initiate(uint16_t h){
    if(!current(h))return false;
    const int rc=ble_gap_security_initiate(h);
    return rc==BLE_HS_EALREADY||rc==BLE_HS_EBUSY||check(rc,"Smart Link security");
}
bool compare_reply(uint16_t h,bool accept){
    if(!current(h))return false;
    struct ble_sm_io io{};io.action=BLE_SM_IOACT_NUMCMP;io.numcmp_accept=accept;
    return check(ble_sm_inject_io(h,&io),"Smart Link comparison");
}
#else
std::atomic<bool> sim_secure{false},sim_sc{false};
bool sim_start_fail=false;
bool setup_gatt(){sim_secure=false;sim_sc=false;return !sim_start_fail;}
bool advertise(){
    const uint8_t fixture[]={2,1,6};
    return ble_host_advertise(fixture,sizeof(fixture),100,discover_ms);
}
bool initiate(uint16_t h){return current(h);}
bool compare_reply(uint16_t h,bool){return current(h);}
bool secure(uint16_t h,bool require_sc){return current(h)&&sim_secure&&(!require_sc||sim_sc);}
#endif

void finish(){
    live=no_handle;handle=no_handle;accepting=false;authorized=false;
    number=0;deadline=0;access_deadline=0;events.close();state=SmartGattState::Ended;
    releasing=false;context_valid=false;boot_risk_set(BootRisk::None);
}
void end(SmartGattEnd why){
    if(state==SmartGattState::Idle||state==SmartGattState::Ended)return;
    authorized=false;accepting=false;number=0;context_valid=false;
    if(state!=SmartGattState::Stopping){reason=why;state=SmartGattState::Stopping;retry_release_at=millis();}
    if(ble_exclusive_owner()!=owner){finish();return;}
    if(!releasing&&expired(millis(),retry_release_at)){
        // Retry only acquiring the transition lock. Once release starts,
        // the Bluetooth manager alone handles any failed host teardown.
        retry_release_at=millis()+1000;
        RadioTransition lock;if(!lock)return;
        releasing=true;
        if(ble_exclusive_release(owner))finish();
    }
}
void ready(uint32_t now){
    number=0;state=SmartGattState::Ready;deadline=now+session_ms;
    access_deadline=deadline;authorized=true;
}
}

bool smart_gatt_start(){
    if(smart_gatt_active())return false;
    if(radio_control_driver_busy()||!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended){
        state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;
    }
    RadioTransition lock;if(!lock){state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;}
    if(!events.open(8,MemoryOwner::Bluetooth)){
        radio_note_failure(RadioFailure::LowMemory,"Smart Link event queue");
        reason=SmartGattEnd::Driver;state=SmartGattState::Ended;return false;
    }
    if(!ble_exclusive_acquire(owner)){
        events.close();state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;
    }
    if(++generation==0)++generation;
    state=SmartGattState::Advertising;reason=SmartGattEnd::None;
    comparison_accepted=security_seen=releasing=false;context_valid=true;number=0;
    authorized=false;overflow=false;live=no_handle;handle=no_handle;
    boot_risk_set(BootRisk::SmartLinkGatt);
    if(!setup_gatt()){end(SmartGattEnd::Driver);return false;}
    deadline=millis()+discover_ms;accepting=true;
    if(!advertise()){end(SmartGattEnd::Driver);return false;}
    boot_risk_set(BootRisk::None);return true;
}
void smart_gatt_stop(){end(SmartGattEnd::Cancelled);}
bool smart_gatt_active(){return state!=SmartGattState::Idle&&state!=SmartGattState::Ended;}
bool smart_gatt_connected(){return live!=no_handle&&smart_gatt_active();}
SmartGattSnapshot smart_gatt_snapshot(){
    const uint32_t now=millis();
    return {state,reason,generation,state==SmartGattState::Compare?number:0,
        smart_gatt_active()&&!expired(now,deadline)?deadline-now:0};
}
bool smart_gatt_capabilities(uint16_t h,uint8_t (&out)[smart_link::capability_bytes]){
    if(!authorized||overflow||!current(h)||expired(millis(),access_deadline)||
       !radio_mode_allows(RadioKind::Bluetooth)||!ble_host_ready()||!secure(h,false))return false;
    smart_link::encode_capabilities(out);return true;
}
bool smart_gatt_confirm(uint32_t token,uint32_t code,bool accept){
    if(!context_valid||token!=generation||expired(millis(),deadline)||!current(handle)||
       overflow||ble_exclusive_owner()!=owner||!ble_host_ready()||radio_manager_stats().suspended||
       !radio_mode_allows(RadioKind::Bluetooth)||radio_control_driver_busy())return false;
    if(state!=SmartGattState::Compare&&state!=SmartGattState::BondApproval)return false;
    if(code!=(state==SmartGattState::Compare?number:0))return false;
    RadioTransition lock;if(!lock)return false;
    if(state==SmartGattState::Compare){
        number=0;comparison_accepted=accept;state=SmartGattState::Confirming;
        if(!compare_reply(handle,accept)){end(SmartGattEnd::Security);return false;}
        if(!accept){end(SmartGattEnd::Rejected);return true;}
    }else{
        if(!accept){end(SmartGattEnd::Rejected);return true;}
        if(!secure(handle,true)){end(SmartGattEnd::Security);return false;}
        ready(millis());
    }
    return true;
}
void smart_gatt_tick(bool allow_ui){
    if(!smart_gatt_active())return;
    if(state==SmartGattState::Stopping){
        if(ble_exclusive_owner()!=owner)finish();
        else end(reason);
        return;
    }
    context_valid=allow_ui;
    if(!allow_ui||radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Bluetooth)){
        end(SmartGattEnd::ContextLost);return;
    }
    if(ble_exclusive_owner()!=owner||!ble_host_ready()){end(SmartGattEnd::Driver);return;}
    if(overflow){end(SmartGattEnd::Driver);return;}
    const auto now=millis();if(expired(now,deadline)){end(SmartGattEnd::Timeout);return;}
    RadioTransition lock;if(!lock)return;
    Event ev{};
    for(unsigned n=0;n<8&&events.receive(ev);++n){
        if(ev.kind==EventKind::AdvEnd){
            if(state==SmartGattState::Advertising&&live==no_handle){end(SmartGattEnd::Timeout);return;}
            continue;
        }
        if(ev.kind==EventKind::Disconnect){end(SmartGattEnd::Disconnected);return;}
        if(!current(ev.handle)){end(SmartGattEnd::Disconnected);return;}
        if(ev.kind==EventKind::Connect&&state==SmartGattState::Advertising){
            handle=ev.handle;state=SmartGattState::Securing;deadline=now+security_ms;
            // A secure restored bond may already be live. New sessions still
            // need explicit approval, never just possession of a stored key.
            if(secure(handle,true)){state=SmartGattState::BondApproval;security_seen=true;}
            else if(!initiate(handle)){end(SmartGattEnd::Security);return;}
        }else if(ev.kind==EventKind::Compare&&state==SmartGattState::Securing&&ev.value<=999999){
            number=ev.value;state=SmartGattState::Compare;
        }else if(ev.kind==EventKind::Encryption){
            if(ev.value||!secure(handle,true)){end(SmartGattEnd::Security);return;}
            if(state==SmartGattState::Confirming&&comparison_accepted){security_seen=true;ready(now);}
            else if(state==SmartGattState::Securing){security_seen=true;state=SmartGattState::BondApproval;}
            else if(state==SmartGattState::BondApproval&&security_seen){} // duplicate successful encryption event
            else{end(SmartGattEnd::Security);return;}
        }else{end(SmartGattEnd::Security);return;}
    }
    if(state==SmartGattState::Ready&&!secure(handle,false))end(SmartGattEnd::Security);
}

#ifdef TWATCH_SIMULATOR
void smart_gatt_sim_connect(uint16_t h){
    new_connection(h);if(current(h)){ble_host_advertising_stop();ble_host_sim_set_connections(1);}
}
void smart_gatt_sim_compare(uint32_t code){post(EventKind::Compare,live,code);}
void smart_gatt_sim_security(bool authenticated,bool bonded,bool sc,uint8_t key_size){
    sim_secure=authenticated&&bonded&&key_size==16;sim_sc=sc;
    authorized=false;post(EventKind::Encryption,live,0);
}
void smart_gatt_sim_disconnect(){disconnected(live);ble_host_sim_set_connections(0);sim_secure=false;}
void smart_gatt_sim_fail_start(bool fail){sim_start_fail=fail;}
void smart_gatt_sim_unsupported_pairing(){post(EventKind::Unsupported,live);}
#endif
