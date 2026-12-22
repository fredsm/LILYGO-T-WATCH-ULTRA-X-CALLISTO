#include "ble_smart_link_coc.h"
#include "ble_nimble_host.h"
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
std::atomic<uint32_t> rx_frames{0},tx_frames{0},rx_bytes{0},tx_bytes{0},stalls{0},denied{0},rx_deadline{0},tx_deadline{0};
SmartCocAuthorized authorize=nullptr;
struct Buffers {CocRx rx;CocTx tx;uint8_t tail[coc_mtu]{};size_t tail_size=0;};
Buffers* buffers=nullptr;
// Ready publishes immutable bytes; Empty/Consumed releases ownership back
// to the producer. The UI never touches host offset, tail, channel or mbuf.
enum class RxSlot:uint8_t { Filling, Ready, Consumed };
std::atomic<RxSlot> rx_slot_state{RxSlot::Filling};
std::atomic<bool> tx_ready{false};
uint16_t last_tx_id=0; // UI only
bool rx_credit=false; // host only
size_t stalled_bytes=0; // Host callback only.

bool permitted(uint16_t h){return authorize&&h==allowed_handle&&authorize(h);}
void fail(CocFault why){fault=why;state=CocState::Fault;}
void progress(std::atomic<uint32_t>& deadline){const uint32_t until=millis()+step_timeout_ms;deadline=until?until:1;}
bool claim(uint16_t h,uint16_t mtu){
    if(mtu<coc_min_peer_mtu||!permitted(h)){++denied;return false;}
    auto expected=CocState::Armed;
    if(!state.compare_exchange_strong(expected,CocState::Opening)){++denied;return false;}
    buffers->rx.begin(frame_limit);rx_credit=false;peer_mtu=mtu;stalled_bytes=0;return true;
}
bool on_connected(uint16_t h){
    if(state!=CocState::Opening||!permitted(h)){fail(CocFault::Security);return false;}
    state=CocState::Connected;return true;
}
bool on_data(const uint8_t* data,size_t n);
void pump();
void kick(){if(state==CocState::Connected&&permitted(allowed_handle))ble_host_post_work();}
bool advance_tx(size_t n,bool& done);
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
constexpr size_t pool_blocks=3,block_bytes=320;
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
    rx_credit=rc==0;return rx_credit;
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
            rx_credit=false;on_data(bytes,n);break;
        }
        case BLE_L2CAP_EVENT_COC_TX_UNSTALLED:
            if(ev->tx_unstalled.chan!=channel||!stalled_bytes||ev->tx_unstalled.status){fail(CocFault::Send);break;}
            // Credit arrival resumes exactly the SDU already owned by NimBLE.
            // Account its bytes once, without resending it.
            if(!permitted(ev->tx_unstalled.conn_handle)||smart_coc_timed_out(millis())){fail(CocFault::Timeout);break;}
            {const auto n=stalled_bytes;stalled_bytes=0;bool done=false;if(!advance_tx(n,done))break;}
            pump();break;
        case BLE_L2CAP_EVENT_COC_DISCONNECTED:
            if(ev->disconnect.chan==channel){channel=nullptr;rx_slot=nullptr;stalled_bytes=0;rx_credit=false;rx_deadline=tx_deadline=0;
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
    return ble_host_register_work(pump)&&ble_l2cap_create_server(coc_psm,coc_mtu,event_cb,nullptr)==0;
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
uint8_t sim_output[2*(coc_header_bytes+max_frame_bytes)]{},sim_stalled[coc_mtu]{};
size_t sim_output_size=0,sim_stalled_size=0;
bool register_server(){return !sim_register_fail&&ble_host_register_work(pump);}
void release_server(){sim_rx_ready=false;sim_output_size=sim_stalled_size=0;sim_credit=true;}
bool rearm(){if(!permitted(allowed_handle))return false;sim_rx_ready=true;rx_credit=true;return true;}
Send send(const uint8_t* data,size_t n){
    if(sim_send_fail||n>sizeof(sim_stalled)||!permitted(allowed_handle))return Send::Failed;
    if(!sim_credit){memcpy(sim_stalled,data,n);sim_stalled_size=n;return Send::Stalled;}
    if(n>sizeof(sim_output)-sim_output_size)return Send::Failed;
    memcpy(sim_output+sim_output_size,data,n);sim_output_size+=n;return Send::Submitted;
}
#endif

// Complete a submitted SDU exactly once (also used after TX_UNSTALLED).
bool advance_tx(size_t n,bool& done){
    const auto size=buffers->tx.payload_size();
    if(!buffers->tx.sent(n)){fail(CocFault::Protocol);return false;}
    done=!buffers->tx.ready();
    if(done){++tx_frames;tx_bytes+=size;tx_deadline=0;tx_ready=false;}
    else progress(tx_deadline);
    return true;
}
bool parse(const uint8_t* data,size_t n){
    size_t consumed=0;
    if(!buffers->rx.append(data,n,consumed)){fail(CocFault::Protocol);return false;}
    buffers->tail_size=n-consumed;
    if(buffers->tail_size)memmove(buffers->tail,data+consumed,buffers->tail_size);
    if(buffers->rx.ready()){
        ++rx_frames;rx_bytes+=buffers->rx.payload_size();rx_deadline=0;
        rx_slot_state=RxSlot::Ready;
    }else progress(rx_deadline);
    return true;
}
// Only the host touches RX credits, the parser and TX cursor. The receive
// credit is independent of TX credits; a complete unread record withholds
// the next SDU. At most one SDU's tail is retained.
void pump(){
    if(state!=CocState::Connected||!permitted(allowed_handle))return;
    if(smart_coc_timed_out(millis())){fail(CocFault::Timeout);return;}
    if(rx_slot_state==RxSlot::Consumed){
        buffers->rx.consumed();rx_slot_state=RxSlot::Filling;
        if(buffers->tail_size&&!parse(buffers->tail,buffers->tail_size))return;
    }
    if(rx_slot_state==RxSlot::Filling&&!rx_credit&&!rearm()){fail(CocFault::Buffer);return;}
    if(stalled_bytes||!tx_ready)return;
    // 260-byte record, peer MTU >=64: at most five synchronous submissions.
    for(unsigned i=0;i<5&&tx_ready;++i){
        const auto max=peer_mtu<coc_mtu?peer_mtu.load():coc_mtu;
        size_t n=0;const auto* p=buffers->tx.next(max,n);
        if(!n){fail(CocFault::Protocol);return;}
        switch(send(p,n)){
            case Send::Stalled:stalled_bytes=n;++stalls;progress(tx_deadline);return;
            case Send::Failed:fail(CocFault::Send);return;
            case Send::Submitted:{bool done=false;if(!advance_tx(n,done)||done)return;break;}
        }
    }
}
bool on_data(const uint8_t* data,size_t n){
    if(state!=CocState::Connected||!permitted(allowed_handle)){fail(CocFault::Security);return false;}
    if(smart_coc_timed_out(millis())){fail(CocFault::Timeout);return false;}
    if(rx_slot_state!=RxSlot::Filling||!n||n>coc_mtu||buffers->tail_size){fail(CocFault::Protocol);return false;}
    if(!parse(data,n))return false;
    pump();return state==CocState::Connected;
}
}

bool smart_coc_register(SmartCocAuthorized fn){
    if(state!=smart_link::CocState::Disabled||!fn)return false;
    fault=smart_link::CocFault::None;rx_frames=tx_frames=rx_bytes=tx_bytes=stalls=denied=0;
    peer_mtu=frame_limit=0;allowed_handle=0xffff;rx_deadline=tx_deadline=0;stalled_bytes=0;rx_credit=false;rx_slot_state=RxSlot::Filling;tx_ready=false;last_tx_id=0;authorize=fn;
    auto* mem=tw_memory::allocate(MemoryOwner::Bluetooth,sizeof(Buffers));
    if(!mem){authorize=nullptr;return false;}
    buffers=new(mem) Buffers{};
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
    if(buffers){buffers->~Buffers();volatile uint8_t* p=reinterpret_cast<volatile uint8_t*>(buffers);
        for(size_t i=0;i<sizeof(*buffers);++i)p[i]=0;
        tw_memory::release(MemoryOwner::Bluetooth,buffers,sizeof(*buffers));buffers=nullptr;}
    allowed_handle=0xffff;rx_deadline=tx_deadline=0;stalled_bytes=0;rx_credit=false;rx_slot_state=RxSlot::Filling;tx_ready=false;last_tx_id=0;
    peer_mtu=frame_limit=0;fault=smart_link::CocFault::None;rx_frames=tx_frames=rx_bytes=tx_bytes=stalls=denied=0;
}
smart_link::CocStats smart_coc_stats(){return {state.load(),fault.load(),peer_mtu.load(),rx_frames.load(),tx_frames.load(),rx_bytes.load(),tx_bytes.load(),stalls.load(),denied.load()};}
bool smart_coc_timed_out(uint32_t now){
    const auto rx=rx_deadline.load(),tx=tx_deadline.load();
    return (rx&&int32_t(now-rx)>=0)||(tx&&int32_t(now-tx)>=0);
}
bool smart_coc_can_send(){return state==CocState::Connected&&permitted(allowed_handle)&&!tx_ready;}
bool smart_coc_transfer_busy(){return state==CocState::Connected&&(tx_ready||rx_deadline||rx_slot_state!=RxSlot::Filling);}
bool smart_coc_has_frame(){return state==CocState::Connected&&rx_slot_state==RxSlot::Ready;}
bool smart_coc_take(Frame& out){
    if(!smart_coc_has_frame()||!permitted(allowed_handle))return false;
    buffers->rx.copy(out);rx_slot_state=RxSlot::Consumed;kick();return true;
}
bool smart_coc_queue(uint16_t id,const uint8_t* data,size_t n){
    if(!smart_coc_can_send()||!id||id<=last_tx_id||!data||!n||n>frame_limit)return false;
    buffers->tx.begin(id,data,n);last_tx_id=id;progress(tx_deadline);tx_ready=true;kick();return true;
}

#ifdef TWATCH_SIMULATOR
bool smart_coc_sim_connect(uint16_t h,uint16_t mtu){if(!claim(h,mtu))return false;return rearm()&&on_connected(h);}
bool smart_coc_sim_receive(uint16_t h,const uint8_t* bytes,size_t n){
    if(!sim_rx_ready||!permitted(h)||state!=smart_link::CocState::Connected)return false;
    sim_rx_ready=false;rx_credit=false;return on_data(bytes,n);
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
    const auto n=stalled_bytes;stalled_bytes=sim_stalled_size=0;bool done=false;
    if(!advance_tx(n,done))return;
    pump();
}
void smart_coc_sim_disconnect(){if(state==smart_link::CocState::Connected){sim_rx_ready=false;state=smart_link::CocState::Closed;}}
void smart_coc_sim_fail_register(bool fail){sim_register_fail=fail;}
void smart_coc_sim_fail_send(bool fail){sim_send_fail=fail;}
#endif
