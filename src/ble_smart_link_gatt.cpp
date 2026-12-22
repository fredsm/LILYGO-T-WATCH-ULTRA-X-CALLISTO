#include "ble_smart_link_gatt.h"
#include "ble_smart_link_manager.h"
#include "ble_link_power.h"
#include "bluetooth_manager.h"
#include "radio_manager.h"
#include "radio_control.h"
#include "tool_queue.h"
#include "boot_recovery.h"
#include <Arduino.h>
#include <atomic>
#include <cstring>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <nimconfig.h>
#include <mbedtls/sha256.h>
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
using smart_link::Channel;
using smart_link::Phase;
enum class EventKind:uint8_t { Connect, Compare, Encryption, Disconnect, AdvEnd, Unsupported, Write, Ack, IndicationFailed };
struct Event {EventKind kind;uint16_t handle;uint32_t value;uint8_t length=0,bytes[smart_link::value_bytes]{};};
ToolQueue<Event> events;
std::atomic<bool> accepting{false},authorized{false},overflow{false};
std::atomic<bool> input_busy{false},transport_started{false},subscription_lost{false};
std::atomic<uint32_t> subscriptions{0};
// GAP/GATT service-change indications may be emitted by NimBLE itself when
// restoring a bond. Do not compete with the standard service's ATT slot.
std::atomic<bool> other_indication{false};
std::atomic<Phase> published_phase{Phase::AwaitHello};
std::atomic<uint32_t> busy_writes{0},rejected_writes{0};
smart_link::GattTransport* transport=nullptr;
smart_link::TransportStats last_transport{};
smart_link::CocStats last_coc{};
uint32_t coc_deadline=0;
std::atomic<uint16_t> coc_selection_pending{0};
std::atomic<uint16_t> live{no_handle};
std::atomic<uint32_t> access_deadline{0};
SmartGattState state=SmartGattState::Idle;
SmartGattEnd reason=SmartGattEnd::None;
uint32_t generation=0,number=0,deadline=0,retry_release_at=0;
uint16_t handle=no_handle,last_outbound_id=0;
bool diagnostic_echo=true;
std::atomic<SmartGattPurpose> purpose{SmartGattPurpose::Diagnostic};
std::atomic<bool> persistent_open{false};
bool persistent(){return purpose==SmartGattPurpose::Persistent;}
bool trusted_mode(){return persistent()||purpose==SmartGattPurpose::TrustedTest;}
bool owns_link(){return persistent()?ble_smart_link_owned():ble_exclusive_owner()==owner;}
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
bool secure(uint16_t h,bool require_sc);
bool bond_fingerprint(uint16_t h,bool require_live,SmartLinkBond& out);
bool access_allowed(uint16_t h){
    return authorized&&!overflow&&!subscription_lost&&current(h)&&(persistent_open||!expired(millis(),access_deadline))&&
        owns_link()&&radio_mode_allows(RadioKind::Bluetooth)&&ble_host_ready()&&
        !radio_manager_stats().suspended&&secure(h,false)&&authorized&&current(h);
}
bool coc_access_allowed(uint16_t h){return subscriptions==3&&access_allowed(h);}
void subscribe(uint16_t h,Channel channel,bool enabled){
    if(!current(h))return;
    const uint32_t bit=channel==Channel::Control?1:2;
    if(enabled)subscriptions.fetch_or(bit);
    else{
        const auto old=subscriptions.fetch_and(~bit);
        if((old&bit)&&transport_started){subscription_lost=true;authorized=false;}
    }
}
SmartGattWrite submit_write(uint16_t h,Channel channel,const uint8_t* bytes,size_t n){
    auto reject=[](SmartGattWrite why){++rejected_writes;return why;};
    if(!access_allowed(h))return reject(SmartGattWrite::Unauthorized);
    if(subscriptions!=3)return reject(SmartGattWrite::NotReady);
    if(!bytes||!n||n>smart_link::value_bytes)return reject(SmartGattWrite::Invalid);
    if(input_busy){++busy_writes;return SmartGattWrite::Busy;}
    const auto phase=published_phase.load();
    if(channel==Channel::Control){
        smart_link::ControlHeader hdr{};
        if(!smart_link::decode_control(bytes,n,hdr))return reject(SmartGattWrite::Invalid);
        if(!((phase==Phase::AwaitHello&&hdr.opcode==smart_link::Opcode::Hello)||
           (phase==Phase::AwaitSelection&&hdr.opcode==smart_link::Opcode::SelectTransport)))
            return reject(SmartGattWrite::NotReady);
    }else{
        smart_link::Fragment fragment{};
        if(phase!=Phase::Active)return reject(SmartGattWrite::NotReady);
        if(!smart_link::decode_fragment(bytes,n,fragment))return reject(SmartGattWrite::Invalid);
    }
    bool expected=false;
    if(!input_busy.compare_exchange_strong(expected,true)){++busy_writes;return SmartGattWrite::Busy;}
    transport_started=true;
    Event ev{EventKind::Write,h,uint32_t(channel)};ev.length=uint8_t(n);memcpy(ev.bytes,bytes,n);
    if(!events.send(ev)){
        // No ambiguous successful ATT write if the bounded queue is full.
        overflow=true;authorized=false;++busy_writes;return SmartGattWrite::Busy;
    }
    return SmartGattWrite::Accepted;
}
void indication_ack(uint16_t h,Channel channel,bool success){
    if(!current(h))return;
    // Open the CoC admission gate in the *host's* status-confirmation
    // callback, not on the later UI tick. The Android socket may connect
    // immediately after its stack acknowledges Status. No earlier packet
    // (including the write response or initial TX event) can arm the gate.
    if(channel==Channel::Control){
        const auto limit=coc_selection_pending.exchange(0);
        if(limit&&success&&!smart_coc_arm(h,limit))success=false;
    }
    if(!success)authorized=false;
    post(success?EventKind::Ack:EventKind::IndicationFailed,h,uint32_t(channel));
}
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
uint16_t control_handle=0,tx_handle=0;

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
// Read the same SC LTK that NimBLE uses for this peripheral's authenticated
// bond. Bind the digest to its stable resolved identity, never the OTA RPA
// or the transient ACL handle. Raw key material stays in this stack frame.
bool bond_fingerprint(uint16_t h,bool require_live,SmartLinkBond& out){
    out={};struct ble_gap_conn_desc d{};
    if(!current(h)||ble_gap_conn_find(h,&d)||
       (require_live&&(!d.sec_state.encrypted||!d.sec_state.authenticated||
                       !d.sec_state.bonded||d.sec_state.key_size!=16)))return false;
    struct ble_store_key_sec key{};key.peer_addr=d.peer_id_addr;key.peer_addr.type&=1;
    struct ble_store_value_sec value{};
    bool ok=ble_store_read_our_sec(&key,&value)==0&&value.sc&&value.authenticated&&
        value.key_size==16&&value.ltk_present;
    constexpr char domain[]="CALLISTO Smart Link Trust v1";
    uint8_t material[sizeof(domain)+7+16]{};
    if(ok){
        memcpy(material,domain,sizeof(domain));
        material[sizeof(domain)]=key.peer_addr.type;
        memcpy(material+sizeof(domain)+1,key.peer_addr.val,6);
        memcpy(material+sizeof(domain)+7,value.ltk,16);
        ok=mbedtls_sha256_ret(material,sizeof(material),out.digest,0)==0;
    }
    volatile uint8_t* bytes=reinterpret_cast<volatile uint8_t*>(&value);
    for(size_t i=0;i<sizeof(value);++i)bytes[i]=0;
    bytes=material;for(size_t i=0;i<sizeof(material);++i)bytes[i]=0;
    if(!ok)out={};
    return ok&&current(h);
}
int smart_access(uint16_t h,uint16_t,struct ble_gatt_access_ctxt* ctxt,void*){
    if(ctxt->op==BLE_GATT_ACCESS_OP_READ_CHR&&
       !ble_uuid_cmp(ctxt->chr->uuid,&capabilities_uuid.u)){
        uint8_t bytes[smart_link::capability_bytes]{};
        if(!smart_gatt_capabilities(h,bytes))return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        return os_mbuf_append(ctxt->om,bytes,sizeof(bytes))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    if(ctxt->op==BLE_GATT_ACCESS_OP_WRITE_CHR){
        const bool control=!ble_uuid_cmp(ctxt->chr->uuid,&control_uuid.u);
        if(!control&&ble_uuid_cmp(ctxt->chr->uuid,&rx_uuid.u))return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
        uint8_t bytes[smart_link::value_bytes]{};
        const auto n=OS_MBUF_PKTLEN(ctxt->om);
        if(!n||n>sizeof(bytes)||os_mbuf_copydata(ctxt->om,0,n,bytes)){
            ++rejected_writes;return access_allowed(h)?BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN:BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        }
        switch(submit_write(h,control?Channel::Control:Channel::Data,bytes,n)){
            case SmartGattWrite::Accepted:return 0;
            case SmartGattWrite::Unauthorized:return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
            case SmartGattWrite::Busy:return BLE_ATT_ERR_INSUFFICIENT_RES;
            case SmartGattWrite::Invalid:return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            default:return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
        }
    }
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
            if(trusted_mode()){
                authorized=false;post(EventKind::Unsupported,ev->passkey.conn_handle);break;
            }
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
        case BLE_GAP_EVENT_SUBSCRIBE:
            if(ev->subscribe.attr_handle==control_handle||ev->subscribe.attr_handle==tx_handle)
                subscribe(ev->subscribe.conn_handle,ev->subscribe.attr_handle==control_handle?Channel::Control:Channel::Data,ev->subscribe.cur_indicate);
            break;
        case BLE_GAP_EVENT_NOTIFY_TX:
            if(ev->notify_tx.indication&&current(ev->notify_tx.conn_handle)){
                if(ev->notify_tx.attr_handle==control_handle||ev->notify_tx.attr_handle==tx_handle){
                    if(ev->notify_tx.status!=0)indication_ack(ev->notify_tx.conn_handle,
                        ev->notify_tx.attr_handle==control_handle?Channel::Control:Channel::Data,ev->notify_tx.status==BLE_HS_EDONE);
                }else other_indication=ev->notify_tx.status==0;
            }
            break;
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
    control_handle=tx_handle=0;characteristics[1].val_handle=&control_handle;characteristics[3].val_handle=&tx_handle;
    services[0]={};services[0].type=BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid=&service_uuid.u;services[0].characteristics=characteristics;
    return check(ble_gatts_count_cfg(services),"Smart Link GATT count")&&
        check(ble_gatts_add_svcs(services),"Smart Link GATT add")&&check(ble_gatts_start(),"Smart Link GATT start")&&control_handle&&tx_handle;
}
bool send_indication(uint16_t h,const smart_link::Packet& packet){
    if(!access_allowed(h)||subscriptions!=3||other_indication)return false;
    auto* mbuf=ble_hs_mbuf_from_flat(packet.bytes,packet.length);
    if(!mbuf)return false;
    // NimBLE takes ownership of the mbuf on success AND error.
    return check(ble_gatts_indicate_custom(h,packet.channel==Channel::Control?control_handle:tx_handle,mbuf),"Smart Link indication");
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
    return check(ble_gap_adv_start(ble_host_address_type(),nullptr,persistent()?15000:discover_ms,&p,gap_event,nullptr),"Smart Link advertise");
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
uint32_t sim_bond_identity=1,sim_key_revision=1;bool sim_bond_known=true;
bool sim_indication_fail=false,sim_indication_pending=false;
smart_link::Packet sim_indication{};
bool setup_gatt(){sim_secure=false;sim_sc=false;return !sim_start_fail;}
bool advertise(){
    const uint8_t fixture[]={2,1,6};
    return ble_host_advertise(fixture,sizeof(fixture),100,persistent()?15000:discover_ms);
}
bool initiate(uint16_t h){return current(h);}
bool compare_reply(uint16_t h,bool){return current(h);}
bool secure(uint16_t h,bool require_sc){return current(h)&&sim_secure&&(!require_sc||sim_sc);}
bool bond_fingerprint(uint16_t h,bool require_live,SmartLinkBond& out){
    out={};if(!current(h)||!sim_bond_known||(require_live&&!secure(h,true)))return false;
    // Deterministic identity/key fixture, not a cryptographic implementation.
    for(unsigned i=0;i<4;++i){
        out.digest[i]=uint8_t(sim_bond_identity>>(8*i));
        out.digest[4+i]=uint8_t(sim_key_revision>>(8*i));
    }
    out.digest[8]=0xa5;return true;
}
bool send_indication(uint16_t h,const smart_link::Packet& packet){
    if(!access_allowed(h)||subscriptions!=3||sim_indication_fail||sim_indication_pending)return false;
    sim_indication=packet;sim_indication_pending=true;return true;
}
#endif

void release_transport(){
    if(!transport)return;
    last_transport=transport->stats();transport->~GattTransport();
    volatile uint8_t* bytes=reinterpret_cast<volatile uint8_t*>(transport);
    for(size_t i=0;i<sizeof(*transport);++i)bytes[i]=0;
    tw_memory::release(MemoryOwner::Bluetooth,transport,sizeof(*transport));transport=nullptr;
}
void finish(){
    persistent_open=false;live=no_handle;handle=no_handle;accepting=false;authorized=false;
    number=0;deadline=0;access_deadline=0;events.close();release_transport();
    last_coc=smart_coc_stats();smart_coc_release();coc_deadline=0;coc_selection_pending=0;state=SmartGattState::Ended;
    subscriptions=0;input_busy=false;transport_started=false;
#ifdef TWATCH_SIMULATOR
    sim_indication_pending=false;sim_indication={};
#endif
    releasing=false;context_valid=false;boot_risk_set(BootRisk::None);
    if(persistent())ble_smart_link_restore_claims();
}
void end(SmartGattEnd why){
    if(state==SmartGattState::Idle||state==SmartGattState::Ended)return;
    authorized=false;accepting=false;number=0;context_valid=false;persistent_open=false;
    if(persistent()&&ble_smart_link_owned())ble_link_reset();
    if(state!=SmartGattState::Stopping){reason=why;state=SmartGattState::Stopping;retry_release_at=millis();}
    if(!owns_link()){finish();return;}
    if((persistent()||!releasing)&&expired(millis(),retry_release_at)){
        // Exclusive releases retry in the Bluetooth manager; the shared
        // adapter retries here and retains its buffers until quiescence.
        retry_release_at=millis()+1000;
        RadioTransition lock;if(!lock)return;
        releasing=true;
        if(persistent()?ble_smart_link_release():ble_exclusive_release(owner))finish();
    }
}
bool trusted_bond(uint16_t h,bool require_live){
    SmartLinkBond bond{};
    return bond_fingerprint(h,require_live,bond)&&smart_link_trust_matches(bond,persistent())&&current(h);
}
void ready(uint32_t now){
    number=0;state=SmartGattState::Ready;deadline=now+(persistent()?30000:session_ms);
    access_deadline=deadline;authorized=true;
}
void approved_security(uint32_t now,bool locally_compared){
    security_seen=true;
    if(purpose==SmartGattPurpose::Enroll){
        // Enrollment is not a service session. Even after numeric comparison
        // require a separate explicit persistent-trust action.
        number=0;state=SmartGattState::TrustApproval;
    }else if(trusted_mode()){
        if(!trusted_bond(handle,true)){end(SmartGattEnd::TrustMismatch);return;}
        ready(now);
        if(persistent())ble_smart_link_registration_done();
    }else if(locally_compared)ready(now);
    else state=SmartGattState::BondApproval;
}
}

namespace {
bool start(SmartGattPurpose requested){
    if(smart_gatt_active())return false;
    last_transport={};last_coc={};busy_writes=0;rejected_writes=0;coc_selection_pending=0;
    if(radio_control_driver_busy()||!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended){
        state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;
    }
    RadioTransition lock;if(!lock){state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;}
    if(!events.open(8,MemoryOwner::Bluetooth)){
        radio_note_failure(RadioFailure::LowMemory,"Smart Link event queue");
        reason=SmartGattEnd::Driver;state=SmartGattState::Ended;return false;
    }
    // Enrollment only needs discovery/security events. No application data
    // or CoC buffers are allocated for this one-shot approval transaction.
    if(requested!=SmartGattPurpose::Enroll){
        void* storage=tw_memory::allocate(MemoryOwner::Bluetooth,sizeof(smart_link::GattTransport));
        if(!storage){
            events.close();radio_note_failure(RadioFailure::LowMemory,"Smart Link frame buffer");
            reason=SmartGattEnd::Driver;state=SmartGattState::Ended;return false;
        }
        transport=new(storage) smart_link::GattTransport{};
    }
    if(!(requested==SmartGattPurpose::Persistent?ble_smart_link_acquire(smart_link_manager_yield):ble_exclusive_acquire(owner))){
        events.close();release_transport();state=SmartGattState::Ended;reason=SmartGattEnd::Busy;return false;
    }
    if(++generation==0)++generation;
    purpose=requested;diagnostic_echo=requested!=SmartGattPurpose::RawTest&&requested!=SmartGattPurpose::Persistent;persistent_open=false;last_outbound_id=0;
    state=SmartGattState::Advertising;reason=SmartGattEnd::None;
    comparison_accepted=security_seen=releasing=false;context_valid=true;number=0;
    authorized=false;overflow=false;live=no_handle;handle=no_handle;
    subscriptions=0;input_busy=false;transport_started=false;subscription_lost=false;other_indication=false;published_phase=Phase::AwaitHello;
    boot_risk_set(BootRisk::SmartLinkGatt);
    if(!setup_gatt()){end(SmartGattEnd::Driver);return false;}
    // Optional CoC registration failure must not break the established GATT
    // fallback. Advertise the capability only if all CoC resources exist.
    if(transport)transport->configure(smart_coc_register(coc_access_allowed),persistent(),persistent());
    deadline=millis()+(persistent()?15000:discover_ms);accepting=true;
    if(!advertise()){end(SmartGattEnd::Driver);return false;}
    if(persistent())ble_smart_link_registration_done();
    boot_risk_set(BootRisk::None);return true;
}
}
bool smart_gatt_start(bool echo){return start(echo?SmartGattPurpose::Diagnostic:SmartGattPurpose::RawTest);}
bool smart_gatt_start_managed(SmartGattPurpose requested){
    if(requested!=SmartGattPurpose::Enroll&&requested!=SmartGattPurpose::TrustedTest&&requested!=SmartGattPurpose::Persistent)return false;
    const auto trust=smart_link_manager_trust();
    if(requested==SmartGattPurpose::Persistent&&!smart_link_manager_enabled())return false;
    if(requested==SmartGattPurpose::Enroll?trust!=SmartLinkTrust::Empty:trust!=SmartLinkTrust::Trusted)return false;
    return start(requested);
}
void smart_gatt_stop(){end(SmartGattEnd::Cancelled);}
bool smart_gatt_active(){return state!=SmartGattState::Idle&&state!=SmartGattState::Ended;}
bool smart_gatt_persistent(){return smart_gatt_active()&&persistent();}
bool smart_gatt_connected(){return live!=no_handle&&smart_gatt_active();}
SmartGattSnapshot smart_gatt_snapshot(){
    const uint32_t now=millis();
    return {state,reason,generation,state==SmartGattState::Compare?number:0,
        smart_gatt_active()&&!persistent_open&&!expired(now,deadline)?deadline-now:0,
        {transport?transport->stats():last_transport,busy_writes.load(),rejected_writes.load(),
         transport?smart_coc_stats():last_coc},purpose.load()};
}
bool smart_gatt_capabilities(uint16_t h,uint8_t (&out)[smart_link::capability_bytes]){
    if(!access_allowed(h))return false;
    smart_link::encode_capabilities(out,smart_link::local_capabilities(smart_coc_available(),true,persistent(),persistent()));return true;
}
bool smart_gatt_confirm(uint32_t token,uint32_t code,bool accept){
    if(!context_valid||token!=generation||expired(millis(),deadline)||!current(handle)||
       overflow||!owns_link()||!ble_host_ready()||radio_manager_stats().suspended||
       !radio_mode_allows(RadioKind::Bluetooth)||radio_control_driver_busy())return false;
    if(state!=SmartGattState::Compare&&state!=SmartGattState::BondApproval&&state!=SmartGattState::TrustApproval)return false;
    if(code!=(state==SmartGattState::Compare?number:0))return false;
    RadioTransition lock;if(!lock)return false;
    if(state==SmartGattState::Compare){
        number=0;comparison_accepted=accept;state=SmartGattState::Confirming;
        if(!compare_reply(handle,accept)){end(SmartGattEnd::Security);return false;}
        if(!accept){end(SmartGattEnd::Rejected);return true;}
    }else{
        if(!accept){end(SmartGattEnd::Rejected);return true;}
        if(!secure(handle,true)){end(SmartGattEnd::Security);return false;}
        if(state==SmartGattState::TrustApproval){
            SmartLinkBond bond{};
            if(purpose!=SmartGattPurpose::Enroll||!bond_fingerprint(handle,true,bond)){
                end(SmartGattEnd::Security);return false;
            }
            if(!smart_link_trust_save_verified(bond)){end(SmartGattEnd::TrustStorage);return false;}
            end(SmartGattEnd::TrustSaved);return true;
        }
        ready(millis());
    }
    return true;
}
namespace {
bool io_ready(uint32_t token){
    if(!transport||state!=SmartGattState::Ready||!context_valid||token!=generation||
       subscriptions!=3||!access_allowed(handle)||transport->timed_out(millis())||smart_coc_timed_out(millis()))return false;
    const auto phase=transport->stats().phase;
    return phase==Phase::Active||(phase==Phase::CocActive&&smart_coc_stats().state==smart_link::CocState::Connected);
}
bool can_send(){
    return transport->stats().phase==Phase::Active?transport->can_send():smart_coc_can_send();
}
SmartLinkIo queue_frame(uint16_t id,const uint8_t* data,size_t size){
    if(!id||!data||!size||size>transport->stats().frame_limit)return SmartLinkIo::Invalid;
    if(!can_send())return SmartLinkIo::WouldBlock;
    const bool ok=transport->stats().phase==Phase::Active?
        transport->queue(id,data,size,millis()):smart_coc_queue(id,data,size);
    if(!ok)return SmartLinkIo::NotReady;
    last_outbound_id=id;return SmartLinkIo::Accepted;
}
SmartLinkIo take_frame(smart_link::Frame& out){
    const bool gatt=transport->stats().phase==Phase::Active;
    if(!(gatt?transport->take(out):smart_coc_take(out)))return SmartLinkIo::WouldBlock;
    if(gatt&&transport->duplex())input_busy=false; // legacy waits for the echo confirmation
    return SmartLinkIo::Accepted;
}
}
uint16_t smart_gatt_link_handle(uint32_t token){return persistent()&&persistent_open&&io_ready(token)?handle:no_handle;}
bool smart_gatt_frame_pending(){
    return transport&&persistent_open&&(transport->stats().phase==Phase::Active?
        transport->rx_ready():smart_coc_has_frame());
}
bool smart_gatt_transfer_busy(){
    return transport&&persistent_open&&(transport->stats().phase==Phase::CocActive?
        smart_coc_transfer_busy():transport->activity());
}
bool smart_link_can_send(uint32_t token){return io_ready(token)&&transport->duplex()&&last_outbound_id!=UINT16_MAX&&can_send();}
SmartLinkIo smart_link_send(uint32_t token,const uint8_t* data,size_t size){
    if(!io_ready(token)||!transport->duplex())return SmartLinkIo::NotReady;
    // IDs never wrap; a new session is needed after 65535 records.
    if(last_outbound_id==UINT16_MAX)return SmartLinkIo::NotReady;
    return queue_frame(uint16_t(last_outbound_id+1),data,size);
}
SmartLinkIo smart_link_receive(uint32_t token,smart_link::Frame& out){
    if(!io_ready(token)||!transport->duplex()||diagnostic_echo)return SmartLinkIo::NotReady;
    const auto result=take_frame(out);
    if(result==SmartLinkIo::Accepted&&!io_ready(token)){out={};return SmartLinkIo::NotReady;}
    return result;
}
void smart_gatt_tick(bool allow_ui){
    if(!smart_gatt_active())return;
    if(state==SmartGattState::Stopping){
        if(!owns_link())finish();
        else end(reason);
        return;
    }
    context_valid=allow_ui;
    if(!allow_ui||radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Bluetooth)){
        end(SmartGattEnd::ContextLost);return;
    }
    if(!owns_link()||!ble_host_ready()){end(SmartGattEnd::Driver);return;}
    if(overflow){end(SmartGattEnd::Driver);return;}
    if(subscription_lost){end(SmartGattEnd::SubscriptionLost);return;}
    const auto now=millis();if(!persistent_open&&expired(now,deadline)){end(SmartGattEnd::Timeout);return;}
    if(state==SmartGattState::Ready&&transport->timed_out(now)){end(SmartGattEnd::TransportTimeout);return;}
    RadioTransition lock;if(!lock)return;
    Event ev{};
    for(unsigned n=0;n<8&&events.receive(ev);++n){
        if(ev.kind==EventKind::AdvEnd){
            if(state==SmartGattState::Advertising&&live==no_handle){end(SmartGattEnd::Timeout);return;}
            continue;
        }
        if(ev.kind==EventKind::Disconnect){end(SmartGattEnd::Disconnected);return;}
        if(!current(ev.handle)){end(SmartGattEnd::Disconnected);return;}
        if(ev.kind==EventKind::IndicationFailed){end(SmartGattEnd::IndicationFailed);return;}
        if(ev.kind==EventKind::Write||ev.kind==EventKind::Ack){
            if(state!=SmartGattState::Ready||!access_allowed(ev.handle)||subscriptions!=3){
                end(subscription_lost?SmartGattEnd::SubscriptionLost:SmartGattEnd::Security);return;
            }
            const auto channel=Channel(ev.value);
            const bool ok=ev.kind==EventKind::Write?transport->consume(channel,ev.bytes,ev.length,now):transport->acknowledge(channel,now);
            if(!ok){++rejected_writes;end(SmartGattEnd::Protocol);return;}
            if(transport->stats().phase==Phase::AwaitCoc&&published_phase!=Phase::AwaitCoc){
                auto coc=smart_coc_stats().state;
                if(coc!=smart_link::CocState::Armed&&coc!=smart_link::CocState::Opening&&coc!=smart_link::CocState::Connected){end(SmartGattEnd::CocFailed);return;}
                coc_deadline=now+smart_link::coc_open_ms;
            }
            published_phase=transport->stats().phase;
            // Non-diagnostic sessions must explicitly negotiate the duplex
            // contract. Legacy clients still get the original visible echo.
            if((!diagnostic_echo||purpose==SmartGattPurpose::TrustedTest)&&published_phase==Phase::AwaitSelection&&!transport->duplex()){
                end(SmartGattEnd::Protocol);return;
            }
            if(persistent()&&published_phase==Phase::AwaitSelection&&
               (!(transport->stats().features&smart_link::ServiceSessions)||transport->stats().frame_limit<sizeof(smart_link::session_probe))){
                end(SmartGattEnd::Protocol);return;
            }
            // An unrelated TX confirmation must never release a queued duplex
            // RX write. Only its own write processing (or take) can do that.
            if(channel==Channel::Control){if(!transport->busy())input_busy=false;}
            else if(ev.kind==EventKind::Write){
                if(!transport->rx_ready()&&(transport->duplex()||!transport->busy()))input_busy=false;
            }else if(!transport->duplex()&&!transport->busy()&&!transport->rx_ready())input_busy=false;
            continue;
        }
        if(ev.kind==EventKind::Connect&&state==SmartGattState::Advertising){
            handle=ev.handle;state=SmartGattState::Securing;deadline=now+security_ms;
            // Diagnostic/enrollment sessions require local approval. A
            // trusted reconnect must already have the enrolled bond. Never
            // initiate fresh pairing with an unrelated/replaced peer.
            if(trusted_mode()&&!trusted_bond(handle,false)){
                end(SmartGattEnd::TrustMismatch);return;
            }
            if(secure(handle,true))approved_security(now,false);
            else if(!initiate(handle)){end(SmartGattEnd::Security);return;}
        }else if(ev.kind==EventKind::Compare&&state==SmartGattState::Securing&&ev.value<=999999){
            if(trusted_mode()){end(SmartGattEnd::TrustMismatch);return;}
            number=ev.value;state=SmartGattState::Compare;
        }else if(ev.kind==EventKind::Encryption){
            if(ev.value||!secure(handle,true)){end(SmartGattEnd::Security);return;}
            if(state==SmartGattState::Confirming&&comparison_accepted)approved_security(now,true);
            else if(state==SmartGattState::Securing)approved_security(now,false);
            else if((state==SmartGattState::BondApproval||state==SmartGattState::TrustApproval)&&security_seen){} // duplicate successful encryption event
            else if(state==SmartGattState::Ready&&trusted_mode()&&security_seen&&!transport_started){
                // The restored link can already be encrypted when Connect
                // is drained, with its initial ENC_CHANGE still queued. Only
                // allow this pre-negotiation duplicate after rechecking trust;
                // never extend the deadline or reauthorize a live transfer.
                if(!trusted_bond(handle,true)){end(SmartGattEnd::TrustMismatch);return;}
                authorized=true;
            }else{end(SmartGattEnd::Security);return;}
        }else{end(SmartGattEnd::Security);return;}
    }
    if(state==SmartGattState::Ready){
        if(!access_allowed(handle)){end(subscription_lost?SmartGattEnd::SubscriptionLost:SmartGattEnd::Security);return;}
        const auto coc=smart_coc_stats();
        if(coc.state==smart_link::CocState::Fault||coc.state==smart_link::CocState::Closed){
            end(coc.fault==smart_link::CocFault::Timeout?SmartGattEnd::TransportTimeout:SmartGattEnd::CocFailed);return;
        }
        if(transport->stats().phase==Phase::AwaitCoc){
            if(coc.state==smart_link::CocState::Connected){transport->coc_connected();published_phase=Phase::CocActive;}
            else if(expired(now,coc_deadline)){
                // Only an unopened channel may return to selection. A native
                // accepted channel must quiesce by ending the entire session.
                if(!smart_coc_unopened()||!transport->coc_unopened()){end(SmartGattEnd::CocFailed);return;}
                published_phase=Phase::AwaitSelection;
            }
        }
        if(persistent()&&(published_phase==Phase::Active||published_phase==Phase::CocActive)){
            persistent_open=true;
            if(last_outbound_id==UINT16_MAX&&!smart_gatt_transfer_busy()){end(SmartGattEnd::Cancelled);return;}
        }
        if(smart_coc_timed_out(now)){end(SmartGattEnd::TransportTimeout);return;}
        // The diagnostic is a UI consumer of the same bounded slots. It
        // waits for TX capacity before taking RX (no hidden echo queue).
        if(diagnostic_echo&&(transport->stats().phase==Phase::Active?transport->rx_ready():smart_coc_has_frame())&&io_ready(generation)&&can_send()){
            smart_link::Frame frame{};
            if(take_frame(frame)==SmartLinkIo::Accepted){
                const auto result=transport->duplex()?smart_link_send(generation,frame.bytes,frame.length):
                    queue_frame(frame.id,frame.bytes,frame.length);
                if(result!=SmartLinkIo::Accepted){end(SmartGattEnd::Protocol);return;}
                // Simulator failures and asynchronous host failures are not
                // reported as successful delivery.
                if(smart_coc_stats().state==smart_link::CocState::Fault){end(SmartGattEnd::CocFailed);return;}
            }
        }
        smart_link::Packet packet{};
        if(!other_indication&&transport->next(packet,now)){
            if(packet.channel==Channel::Control&&packet.bytes[1]==uint8_t(smart_link::Opcode::Status)&&
               transport->stats().selected==smart_link::Transport::Coc)coc_selection_pending=transport->stats().frame_limit;
            if(!send_indication(handle,packet)){end(SmartGattEnd::IndicationFailed);return;}
        }
    }
}

#ifdef TWATCH_SIMULATOR
void smart_gatt_sim_bond(uint32_t identity,uint32_t revision,bool known){sim_bond_identity=identity;sim_key_revision=revision;sim_bond_known=known;}
void smart_gatt_sim_connect(uint16_t h){
    new_connection(h);if(current(h)){ble_host_advertising_stop();ble_host_sim_set_connections(1);}
}
void smart_gatt_sim_compare(uint32_t code){post(EventKind::Compare,live,code);}
void smart_gatt_sim_security(bool authenticated,bool bonded,bool sc,uint8_t key_size){
    sim_secure=authenticated&&bonded&&key_size==16;sim_sc=sc;
    if(sim_secure&&sc)ble_host_sim_set_authenticated(live);
    authorized=false;post(EventKind::Encryption,live,0);
}
void smart_gatt_sim_disconnect(){disconnected(live);ble_host_sim_set_connections(0);sim_secure=false;}
void smart_gatt_sim_fail_start(bool fail){sim_start_fail=fail;}
void smart_gatt_sim_unsupported_pairing(){post(EventKind::Unsupported,live);}
void smart_gatt_sim_subscribe(uint16_t h,Channel channel,bool enabled){subscribe(h,channel,enabled);}
SmartGattWrite smart_gatt_sim_write(uint16_t h,Channel channel,const uint8_t* bytes,size_t n){return submit_write(h,channel,bytes,n);}
bool smart_gatt_sim_indication(smart_link::Packet& out){
    if(!sim_indication_pending)return false;
    out=sim_indication;return true;
}
void smart_gatt_sim_ack(uint16_t h,Channel channel,bool success){
    if(current(h)&&sim_indication_pending&&sim_indication.channel==channel){sim_indication_pending=false;sim_indication={};}
    indication_ack(h,channel,success);
}
void smart_gatt_sim_fail_indication(bool fail){sim_indication_fail=fail;}
#endif
