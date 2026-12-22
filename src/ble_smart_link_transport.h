#pragma once
#include "ble_smart_link_protocol.h"
#include <cstring>

namespace smart_link {
enum class Phase:uint8_t { AwaitHello, AwaitSelection, Active, AwaitCoc, CocActive };
struct TransportStats {
    Phase phase=Phase::AwaitHello;
    uint16_t frame_limit=0;
    uint32_t rx_frames=0,tx_frames=0,rx_bytes=0,tx_bytes=0;
    Transport selected=Transport::None;
    uint16_t features=0;
};
struct Packet {Channel channel=Channel::Control;uint8_t length=0,bytes[value_bytes]{};};

// UI-owned negotiation and bounded independent RX/TX slots. No application
// dispatch or dynamic queues. Each indication must be confirmed.
class GattTransport {
public:
    void configure(bool coc,bool services=false,bool gateway=false){local_=local_capabilities(coc,true,services,gateway);}
    const TransportStats& stats()const{return stats_;}
    bool busy()const{return pending_!=Pending::None;}
    bool activity()const{return busy()||received_!=0;}
    bool duplex()const{return (common_&DuplexRecords)!=0;}
    bool rx_ready()const{return received_&&received_==rx_.length;}
    bool can_send()const{return stats_.phase==Phase::Active&&!busy();}
    bool timed_out(uint32_t now)const{return (busy()&&int32_t(now-deadline_)>=0)||
        (received_&&!rx_ready()&&int32_t(now-rx_deadline_)>=0);}
    bool take(Frame& out){
        if(!rx_ready())return false;
        out=rx_;rx_={};received_=0;return true;
    }
    bool queue(uint16_t id,const uint8_t* data,size_t n,uint32_t now){
        if(!can_send()||!id||id<=last_tx_||!data||!n||n>stats_.frame_limit)return false;
        tx_.id=id;tx_.length=uint16_t(n);memcpy(tx_.bytes,data,n);
        sent_=0;pending_=Pending::Data;deadline_=now+step_timeout_ms;return true;
    }
    // The adapter calls these only after selection's indication confirmation.
    bool coc_connected(){if(stats_.phase!=Phase::AwaitCoc)return false;stats_.phase=Phase::CocActive;return true;}
    bool coc_unopened(){if(stats_.phase!=Phase::AwaitCoc)return false;stats_.phase=Phase::AwaitSelection;stats_.selected=Transport::None;return true;}
    bool consume(Channel channel,const uint8_t* bytes,size_t n,uint32_t now){
        if(timed_out(now))return false;
        if(channel==Channel::Control){
            ControlHeader h{};
            if(busy()||received_||n>value_bytes||!decode_control(bytes,n,h)||h.request_id<=request_)return false;
            const auto* payload=bytes+control_header_bytes;
            if(stats_.phase==Phase::AwaitHello&&h.opcode==Opcode::Hello){
                Capabilities peer{};
                if(!decode_capabilities(payload,h.payload_size,peer))return false;
                common_=uint16_t(peer.features&local_.features&known_features);stats_.features=common_;
                // A CoC-capable phone echoes the PSM read from the watch; it
                // does not expose a phone-side server PSM in this contract.
                if((common_&L2capCoc)&&peer.psm!=local_.psm)return false;
                if(!(common_&(GattFallback|L2capCoc)))return false;
                stats_.frame_limit=peer.max_frame<max_frame_bytes?peer.max_frame:max_frame_bytes;
                pending_=Pending::Hello;
            }else if(stats_.phase==Phase::AwaitSelection&&h.opcode==Opcode::SelectTransport&&h.payload_size==1){
                if(payload[0]==uint8_t(Transport::Gatt)&&(common_&GattFallback))stats_.selected=Transport::Gatt;
                else if(payload[0]==uint8_t(Transport::Coc)&&(common_&L2capCoc))stats_.selected=Transport::Coc;
                else return false;
                pending_=Pending::Selection;
            }else return false;
            request_=h.request_id;deadline_=now+step_timeout_ms;return true;
        }
        Fragment f{};
        if(stats_.phase!=Phase::Active||rx_ready()||(!duplex()&&busy())||!decode_fragment(bytes,n,f)||f.total>stats_.frame_limit)return false;
        if(!received_){
            if(f.offset||f.id<=last_rx_)return false;
            rx_.id=f.id;rx_.length=f.total;
        }else if(f.id!=rx_.id||f.total!=rx_.length||f.offset!=received_)return false;
        memcpy(rx_.bytes+f.offset,bytes+fragment_header_bytes,f.size);received_+=uint16_t(f.size);
        rx_deadline_=now+step_timeout_ms;
        if(rx_ready()){++stats_.rx_frames;stats_.rx_bytes+=rx_.length;last_rx_=rx_.id;}
        return true;
    }
    // Called at most once per UI tick. The packet remains in flight until an
    // explicit confirmation arrives; no ambiguous automatic retransmission.
    bool next(Packet& out,uint32_t now){
        if(!busy()||waiting_||timed_out(now))return false;
        out={};size_t n=0;
        if(pending_==Pending::Hello){
            uint8_t capabilities[capability_bytes]{};auto negotiated=local_;
            negotiated.features=common_;negotiated.psm=(common_&L2capCoc)?local_.psm:0;
            negotiated.max_frame=stats_.frame_limit;
            encode_capabilities(capabilities,negotiated);
            n=encode_control(out.bytes,Opcode::HelloReply,request_,capabilities,sizeof(capabilities));
        }else if(pending_==Pending::Selection){
            uint8_t status[4]={0,uint8_t(stats_.selected),0,0};put16(status+2,stats_.frame_limit);
            n=encode_control(out.bytes,Opcode::Status,request_,status,sizeof(status));
        }else{
            out.channel=Channel::Data;
            n=encode_fragment(out.bytes,tx_.id,sent_,tx_.length,tx_.bytes);
        }
        if(!n)return false;
        out.length=uint8_t(n);in_flight_=out.length;waiting_=true;
        deadline_=now+step_timeout_ms;return true;
    }
    bool acknowledge(Channel channel,uint32_t now){
        if(!busy()||!waiting_||timed_out(now)||channel!=(pending_==Pending::Data?Channel::Data:Channel::Control))return false;
        waiting_=false;deadline_=now+step_timeout_ms;
        if(pending_==Pending::Hello){stats_.phase=Phase::AwaitSelection;pending_=Pending::None;}
        else if(pending_==Pending::Selection){stats_.phase=stats_.selected==Transport::Coc?Phase::AwaitCoc:Phase::Active;pending_=Pending::None;}
        else{
            sent_+=uint16_t(in_flight_-fragment_header_bytes);
            if(sent_==tx_.length){
                ++stats_.tx_frames;stats_.tx_bytes+=tx_.length;last_tx_=tx_.id;
                tx_={};sent_=0;pending_=Pending::None;
            }
        }
        in_flight_=0;return true;
    }
private:
    enum class Pending:uint8_t { None, Hello, Selection, Data };
    TransportStats stats_{};
    Capabilities local_=local_capabilities();uint16_t common_=0;
    Pending pending_=Pending::None;
    bool waiting_=false;
    uint8_t in_flight_=0;
    uint16_t request_=0,last_rx_=0,last_tx_=0,received_=0,sent_=0;
    uint32_t deadline_=0,rx_deadline_=0;
    Frame rx_{},tx_{};
};
}
