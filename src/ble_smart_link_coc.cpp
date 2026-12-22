#include "ble_smart_link_coc.h"
#include "memory_manager.h"
#include <Arduino.h>
#include <atomic>
#include <new>
#ifndef TWATCH_SIMULATOR
#include <nimconfig.h>
extern "C" {
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/include/host/ble_l2cap.h"
}
#endif

namespace {
using namespace smart_link;
enum class Send:uint8_t { Submitted, Stalled, Failed };
std::atomic<CocState> state{CocState::Disabled};
std::atomic<CocFault> fault{CocFault::None};
std::atomic<uint16_t> allowed_handle{0xffff},frame_limit{0},peer_mtu{0};
std::atomic<uint32_t> rx_frames{0},tx_frames{0},rx_bytes{0},tx_bytes{0},stalls{0},denied{0},progress_deadline{0};
SmartCocAuthorized authorize=nullptr;
CocStream* stream=nullptr;
size_t stalled_bytes=0; // Host callback only.

bool permitted(uint16_t h){return authorize&&h==allowed_handle&&authorize(h);}
void fail(CocFault why){fault=why;state=CocState::Fault;}
void progress(){const uint32_t until=millis()+step_timeout_ms;progress_deadline=until?until:1;}
bool claim(uint16_t h,uint16_t mtu){
    if(mtu<coc_min_peer_mtu||!permitted(h)){++denied;return false;}
    auto expected=CocState::Armed;
    if(!state.compare_exchange_strong(expected,CocState::Opening)){++denied;return false;}
    stream->begin(frame_limit);peer_mtu=mtu;stalled_bytes=0;return true;
}
bool on_connected(uint16_t h){
    if(state!=CocState::Opening||!permitted(h)){fail(CocFault::Security);return false;}
    state=CocState::Connected;return true;
}
bool on_data(const uint8_t* data,size_t n);
void pump();
bool rearm();
Send send(const uint8_t* data,size_t n);

#ifndef TWATCH_SIMULATOR
// The pinned CoC host retains its receive slot even after DATA_RECEIVED.
// Keep that mbuf owned by the channel until recv_ready installs a replacement;
// if the session stops first, the host cleans it up exactly once. One credit
// per SDU is essential: no second SDU may arrive while that slot is held.
static_assert(MYNEWT_VAL(BLE_L2CAP_COC_MAX_NUM)==1,"Smart Link requires one CoC channel");
static_assert(MYNEWT_VAL(BLE_L2CAP_COC_MPS)>=coc_mtu+2,"CoC must fit one receive credit");
static_assert(CONFIG_BT_NIMBLE_L2CAP_COC_SDU_BUFF_COUNT==1,"CoC requires a single native RX slot");
constexpr size_t pool_blocks=2,block_bytes=320;
constexpr size_t pool_bytes=OS_MEMPOOL_SIZE(pool_blocks,block_bytes)*sizeof(os_membuf_t);
os_mempool pool{};os_mbuf_pool mbufs{};void* pool_storage=nullptr;bool pool_registered=false;
ble_l2cap_chan* channel=nullptr;os_mbuf* rx_slot=nullptr;

os_mbuf* take_mbuf(){
    auto* m=os_mbuf_get_pkthdr(&mbufs,0);
    if(m&&OS_MBUF_TRAILINGSPACE(m)<coc_mtu){os_mbuf_free_chain(m);return nullptr;}
    return m;
}
bool rearm(){
    if(!channel||!permitted(allowed_handle))return false;
    auto* replacement=take_mbuf();if(!replacement)return false;
    // The pinned recv_ready implementation stores the new slot before its
    // connection lookup. Single-buffer config excludes its pre-store EBUSY.
    // All calls are from the host callback for a still-live channel.
    auto* old=rx_slot;rx_slot=replacement;
    const int rc=ble_l2cap_recv_ready(channel,replacement);
    if(old)os_mbuf_free_chain(old);
    return rc==0;
}
Send send(const uint8_t* data,size_t n){
    if(!channel||!permitted(allowed_handle))return Send::Failed;
    auto* m=take_mbuf();if(!m)return Send::Failed;
    if(os_mbuf_append(m,data,uint16_t(n))){os_mbuf_free_chain(m);return Send::Failed;}
    const int rc=ble_l2cap_send(channel,m);
    if(!rc)return Send::Submitted;
    if(rc==BLE_HS_ESTALLED)return Send::Stalled; // host retains in-flight mbuf
    // With the pinned implementation only these early errors leave the
    // mbuf unconsumed. Subsequent TX failures free it internally. Never retry
    // a possibly partially transmitted SDU.
    if(rc==BLE_HS_EBADDATA||rc==BLE_HS_EBUSY)os_mbuf_free_chain(m);
    return Send::Failed;
}
int event_cb(ble_l2cap_event* ev,void*){
    switch(ev->type){
        case BLE_L2CAP_EVENT_COC_ACCEPT:
            if(!claim(ev->accept.conn_handle,ev->accept.peer_sdu_size))return BLE_HS_EAUTHOR;
            channel=ev->accept.chan;
            if(!rearm()){channel=nullptr;rx_slot=nullptr;fail(CocFault::Buffer);return BLE_HS_ENOMEM;}
            return 0;
        case BLE_L2CAP_EVENT_COC_CONNECTED:
            if(ev->connect.chan!=channel||ev->connect.status){fail(CocFault::Closed);break;}
            on_connected(ev->connect.conn_handle);break;
        case BLE_L2CAP_EVENT_COC_DATA_RECEIVED:{
            if(ev->receive.chan!=channel||ev->receive.sdu_rx!=rx_slot||!rx_slot){fail(CocFault::Buffer);break;}
            if(!permitted(ev->receive.conn_handle)||state!=CocState::Connected){fail(CocFault::Security);break;}
            uint8_t bytes[coc_mtu]{};const auto n=OS_MBUF_PKTLEN(rx_slot);
            if(!n||n>sizeof(bytes)||os_mbuf_copydata(rx_slot,0,n,bytes)){fail(CocFault::Protocol);break;}
            on_data(bytes,n);break;
        }
        case BLE_L2CAP_EVENT_COC_TX_UNSTALLED:
            if(ev->tx_unstalled.chan!=channel||!stalled_bytes||ev->tx_unstalled.status){fail(CocFault::Send);break;}
            // Credit arrival resumes exactly the SDU already owned by NimBLE.
            // Account its bytes once, without resending it.
            if(!permitted(ev->tx_unstalled.conn_handle)||smart_coc_timed_out(millis())){fail(CocFault::Timeout);break;}
            {const auto size=stream->payload_size();const auto n=stalled_bytes;stalled_bytes=0;
             if(!stream->sent(n)){fail(CocFault::Protocol);break;}
             if(!stream->ready()){++tx_frames;tx_bytes+=size;}}
            pump();break;
        case BLE_L2CAP_EVENT_COC_DISCONNECTED:
            if(ev->disconnect.chan==channel){channel=nullptr;rx_slot=nullptr;stalled_bytes=0;progress_deadline=0;
                if(state!=CocState::Fault)state=CocState::Closed;}
            break;
        case BLE_L2CAP_EVENT_COC_PEER_RECONFIGURED:
        case BLE_L2CAP_EVENT_COC_RECONFIG_COMPLETED:fail(CocFault::Parameters);break;
        default:break;
    }
    return 0;
}
bool register_server(){
    pool_storage=tw_memory::allocate(MemoryOwner::Bluetooth,pool_bytes);
    if(!pool_storage)return false;
    if(os_mempool_init(&pool,pool_blocks,block_bytes,pool_storage,"smart_coc"))return false;
    pool_registered=true;
    if(os_mbuf_pool_init(&mbufs,&pool,block_bytes,pool_blocks))return false;
    auto* probe=take_mbuf();if(!probe)return false;os_mbuf_free_chain(probe);
    return ble_l2cap_create_server(coc_psm,coc_mtu,event_cb,nullptr)==0;
}
void release_server(){
    // Only after the host has returned all channel RX/TX buffers. Do not
    // manually free rx_slot: the pinned host's cleanup owns that pointer.
    channel=nullptr;rx_slot=nullptr;
    if(pool_registered){os_mempool_unregister(&pool);pool_registered=false;}
    tw_memory::release(MemoryOwner::Bluetooth,pool_storage,pool_bytes);pool_storage=nullptr;
}
#else
bool sim_register_fail=false,sim_send_fail=false,sim_credit=true,sim_rx_ready=false;
uint8_t sim_output[coc_header_bytes+max_frame_bytes]{},sim_stalled[coc_mtu]{};
size_t sim_output_size=0,sim_stalled_size=0;
bool register_server(){return !sim_register_fail;}
void release_server(){sim_rx_ready=false;sim_output_size=sim_stalled_size=0;sim_credit=true;}
bool rearm(){if(!permitted(allowed_handle))return false;sim_rx_ready=true;return true;}
Send send(const uint8_t* data,size_t n){
    if(sim_send_fail||n>sizeof(sim_stalled)||!permitted(allowed_handle))return Send::Failed;
    if(!sim_credit){memcpy(sim_stalled,data,n);sim_stalled_size=n;return Send::Stalled;}
    if(n>sizeof(sim_output)-sim_output_size)return Send::Failed;
    memcpy(sim_output+sim_output_size,data,n);sim_output_size+=n;return Send::Submitted;
}
#endif

// At most five segments: 260-byte record, peer MTU >=64. No waiting or
// worker on the NimBLE task. A stalled segment is resumed by the host only.
void pump(){
    if(state!=CocState::Connected||!permitted(allowed_handle)){fail(CocFault::Security);return;}
    if(stalled_bytes)return;
    for(unsigned i=0;i<5&&stream->ready();++i){
        const auto max=peer_mtu<coc_mtu?peer_mtu.load():coc_mtu;
        size_t n=0;const auto* p=stream->next(max,n);const auto size=stream->payload_size();
        if(!p||!n){fail(CocFault::Protocol);return;}
        switch(send(p,n)){
            case Send::Stalled:stalled_bytes=n;++stalls;progress();return;
            case Send::Failed:fail(CocFault::Send);return;
            case Send::Submitted:
                if(!stream->sent(n)){fail(CocFault::Protocol);return;}
                if(!stream->ready()){++tx_frames;tx_bytes+=size;}
                progress();break;
        }
    }
    if(stream->ready()){fail(CocFault::Protocol);return;}
    if(!stream->partial())progress_deadline=0;
    if(!rearm())fail(CocFault::Buffer); // issue the next one-SDU credit only now
}
bool on_data(const uint8_t* data,size_t n){
    if(state!=CocState::Connected||!permitted(allowed_handle)){fail(CocFault::Security);return false;}
    if(smart_coc_timed_out(millis())){fail(CocFault::Timeout);return false;}
    if(stalled_bytes||!stream->append(data,n)){fail(CocFault::Protocol);return false;}
    progress();
    if(stream->ready()){++rx_frames;rx_bytes+=stream->payload_size();pump();}
    else if(!rearm())fail(CocFault::Buffer);
    return state==CocState::Connected;
}
}

bool smart_coc_register(SmartCocAuthorized fn){
    if(state!=smart_link::CocState::Disabled||!fn)return false;
    fault=smart_link::CocFault::None;rx_frames=tx_frames=rx_bytes=tx_bytes=stalls=denied=0;
    peer_mtu=frame_limit=0;allowed_handle=0xffff;progress_deadline=0;stalled_bytes=0;authorize=fn;
    auto* mem=tw_memory::allocate(MemoryOwner::Bluetooth,sizeof(smart_link::CocStream));
    if(!mem){authorize=nullptr;return false;}
    stream=new(mem) smart_link::CocStream{};
    if(!register_server()){smart_coc_release();return false;}
    state=smart_link::CocState::Idle;return true;
}
bool smart_coc_available(){return state!=smart_link::CocState::Disabled;}
bool smart_coc_arm(uint16_t h,uint16_t limit){
    if(state!=smart_link::CocState::Idle||!limit||limit>smart_link::max_frame_bytes||!authorize||!authorize(h))return false;
    allowed_handle=h;frame_limit=limit;state=smart_link::CocState::Armed;return true;
}
bool smart_coc_unopened(){auto expected=smart_link::CocState::Armed;return state.compare_exchange_strong(expected,smart_link::CocState::Idle);}
void smart_coc_release(){
    state=smart_link::CocState::Disabled;authorize=nullptr;release_server();
    if(stream){stream->~CocStream();volatile uint8_t* p=reinterpret_cast<volatile uint8_t*>(stream);
        for(size_t i=0;i<sizeof(*stream);++i)p[i]=0;
        tw_memory::release(MemoryOwner::Bluetooth,stream,sizeof(*stream));stream=nullptr;}
    allowed_handle=0xffff;progress_deadline=0;stalled_bytes=0;
    peer_mtu=frame_limit=0;fault=smart_link::CocFault::None;rx_frames=tx_frames=rx_bytes=tx_bytes=stalls=denied=0;
}
smart_link::CocStats smart_coc_stats(){return {state.load(),fault.load(),peer_mtu.load(),rx_frames.load(),tx_frames.load(),rx_bytes.load(),tx_bytes.load(),stalls.load(),denied.load()};}
bool smart_coc_timed_out(uint32_t now){const auto until=progress_deadline.load();return until&&int32_t(now-until)>=0;}

#ifdef TWATCH_SIMULATOR
bool smart_coc_sim_connect(uint16_t h,uint16_t mtu){if(!claim(h,mtu))return false;return rearm()&&on_connected(h);}
bool smart_coc_sim_receive(uint16_t h,const uint8_t* bytes,size_t n){
    if(!sim_rx_ready||!permitted(h)||state!=smart_link::CocState::Connected)return false;
    sim_rx_ready=false;return on_data(bytes,n);
}
bool smart_coc_sim_take_tx(uint8_t* out,size_t capacity,size_t& n){
    n=sim_output_size;if(!out||!n||n>capacity)return false;
    memcpy(out,sim_output,n);sim_output_size=0;return true;
}
void smart_coc_sim_credit(bool available){
    sim_credit=available;if(!available||!stalled_bytes||state!=smart_link::CocState::Connected)return;
    if(!permitted(allowed_handle)||smart_coc_timed_out(millis())){fail(smart_link::CocFault::Timeout);return;}
    if(sim_stalled_size>sizeof(sim_output)-sim_output_size){fail(smart_link::CocFault::Buffer);return;}
    memcpy(sim_output+sim_output_size,sim_stalled,sim_stalled_size);sim_output_size+=sim_stalled_size;
    const auto size=stream->payload_size();const auto n=stalled_bytes;stalled_bytes=sim_stalled_size=0;
    if(!stream->sent(n)){fail(smart_link::CocFault::Protocol);return;}
    if(!stream->ready()){++tx_frames;tx_bytes+=size;}
    pump();
}
void smart_coc_sim_disconnect(){if(state==smart_link::CocState::Connected){sim_rx_ready=false;state=smart_link::CocState::Closed;}}
void smart_coc_sim_fail_register(bool fail){sim_register_fail=fail;}
void smart_coc_sim_fail_send(bool fail){sim_send_fail=fail;}
#endif
