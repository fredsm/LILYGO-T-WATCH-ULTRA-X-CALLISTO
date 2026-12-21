#include "ble_gatt_inspector.h"
#include "tool_queue.h"
#include "radio_manager.h"
#include <Arduino.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#ifndef TWATCH_SIMULATOR
#include <nimconfig.h>
extern "C" {
#include "nimble/nimble/host/include/host/ble_hs.h"
}
#endif
namespace {
constexpr auto owner=BleOwner::GattExplorer;
constexpr unsigned max_services=16,max_lines=48;
constexpr uint32_t timeout_ms=20000;
enum class Phase:uint8_t { Idle, Connecting, StartServices, Services, StartChars, Chars, Complete, Failed, Cancelled };
std::atomic<Phase> phase{Phase::Idle};
std::atomic<bool> truncated{false};
std::atomic<unsigned> emitted{0};
ToolQueue<BleInspectLine> lines;
uint32_t started=0;
bool releasing=false;
void emit(const char* value){
    if(emitted>=max_lines){truncated=true;return;}
    BleInspectLine line{};
    snprintf(line.text,sizeof(line.text),"%s",value);
    if(!lines.send(line))truncated=true;
    else ++emitted;
}
#ifndef TWATCH_SIMULATOR
struct Service {uint16_t first,last;char uuid[37];};
Service services[max_services]{};
std::atomic<unsigned> service_count{0};
unsigned next_service=0;
std::atomic<uint16_t> handle{BLE_HS_CONN_HANDLE_NONE};
void uuid_text(const ble_uuid_t* uuid,char out[37]){
    if(uuid->type==BLE_UUID_TYPE_16)snprintf(out,37,"0x%04X",reinterpret_cast<const ble_uuid16_t*>(uuid)->value);
    else if(uuid->type==BLE_UUID_TYPE_32)snprintf(out,37,"0x%08lX",(unsigned long)reinterpret_cast<const ble_uuid32_t*>(uuid)->value);
    else ble_uuid_to_str(uuid,out);
}
int gap(struct ble_gap_event* ev,void*){
    if(ev->type==BLE_GAP_EVENT_CONNECT&&phase==Phase::Connecting){
        if(ev->connect.status){phase=Phase::Failed;return 0;}
        handle=ev->connect.conn_handle;phase=Phase::StartServices;
    }else if(ev->type==BLE_GAP_EVENT_DISCONNECT){
        handle=BLE_HS_CONN_HANDLE_NONE;
        auto p=phase.load();
        if(p==Phase::Connecting||p==Phase::StartServices||p==Phase::Services||p==Phase::StartChars||p==Phase::Chars)
            phase=Phase::Failed;
    }
    return 0;
}
int service_result(uint16_t conn,const struct ble_gatt_error* error,const struct ble_gatt_svc* service,void*){
    if(conn!=handle||phase!=Phase::Services)return 0;
    if(error->status==BLE_HS_EDONE){phase=Phase::StartChars;return 0;}
    if(error->status||!service){phase=Phase::Failed;return 0;}
    const auto n=service_count.load();
    if(n>=max_services){truncated=true;return 0;}
    auto& s=services[n];s.first=service->start_handle;s.last=service->end_handle;
    uuid_text(&service->uuid.u,s.uuid);service_count=n+1;
    return 0;
}
int char_result(uint16_t conn,const struct ble_gatt_error* error,const struct ble_gatt_chr* chr,void*){
    if(conn!=handle||phase!=Phase::Chars)return 0;
    if(error->status==BLE_HS_EDONE){phase=Phase::StartChars;return 0;}
    if(error->status||!chr){phase=Phase::Failed;return 0;}
    char uuid[37]{},line[52]{};
    uuid_text(&chr->uuid.u,uuid);
    const auto p=chr->properties;
    snprintf(line,sizeof(line)," %s %c%c%c",uuid,p&0x02?'R':'-',p&0x0c?'W':'-',p&0x30?'N':'-');
    emit(line);return 0;
}
#endif
}
bool ble_inspect_begin(ble_scan_cb_t scanner,const uint8_t address[6],uint8_t type){
    RadioTransition lock;
    if(!lock||!address||type>1||ble_exclusive_owner()==owner)return false;
    lines.close();
    if(!lines.open(max_lines,MemoryOwner::Bluetooth)){
        radio_note_failure(RadioFailure::LowMemory,"GATT discovery queue");return false;
    }
    if(!ble_scan_promote(scanner,owner)){lines.close();return false;}
    truncated=false;emitted=0;started=millis();releasing=false;phase=Phase::Connecting;
#ifdef TWATCH_SIMULATOR
    (void)address;(void)type;
#else
    service_count=0;next_service=0;handle=BLE_HS_CONN_HANDLE_NONE;
    ble_addr_t peer{};peer.type=type;
    for(unsigned i=0;i<6;++i)peer.val[i]=address[5-i];
    const int rc=ble_gap_connect(ble_host_address_type(),&peer,8000,nullptr,gap,nullptr);
    if(rc){radio_note_failure(RadioFailure::Driver,"NimBLE GATT connect",rc);phase=Phase::Failed;}
#endif
    return true;
}
void ble_inspect_tick(){
    auto p=phase.load();
    if(p==Phase::Idle)return;
    if(ble_exclusive_owner()!=owner){
        if(p==Phase::Cancelled){lines.close();phase=Phase::Idle;}
        else if(p!=Phase::Complete&&p!=Phase::Failed)phase=Phase::Failed;
        return;
    }
    if(p==Phase::Complete||p==Phase::Failed||p==Phase::Cancelled){
        if(!releasing){releasing=true;ble_exclusive_release(owner);}
        return;
    }
    if(!radio_mode_allows(RadioKind::Bluetooth)||radio_manager_stats().suspended){ble_inspect_stop();return;}
    if(!ble_host_ready()||millis()-started>=timeout_ms){phase=Phase::Failed;return;}
#ifdef TWATCH_SIMULATOR
    if(p==Phase::Connecting){ble_host_sim_set_connections(1);emit("SVC 0x180F");emit(" 0x2A19 R-N");phase=Phase::Complete;}
#else
    RadioTransition lock;if(!lock)return;
    if(p==Phase::StartServices){
        Phase expected=Phase::StartServices;
        if(!phase.compare_exchange_strong(expected,Phase::Services))return;
        if(ble_gattc_disc_all_svcs(handle,service_result,nullptr))phase=Phase::Failed;
    }else if(p==Phase::StartChars){
        if(next_service>=service_count||emitted>=max_lines){
            if(next_service<service_count)truncated=true;
            phase=Phase::Complete;return;
        }
        Phase expected=Phase::StartChars;
        if(!phase.compare_exchange_strong(expected,Phase::Chars))return;
        const auto& s=services[next_service++];
        char line[52]{};snprintf(line,sizeof(line),"SVC %s",s.uuid);emit(line);
        if(ble_gattc_disc_all_chrs(handle,s.first,s.last,char_result,nullptr))phase=Phase::Failed;
    }
#endif
}
void ble_inspect_stop(){
    phase=Phase::Cancelled;
    if(ble_exclusive_owner()==owner){releasing=true;ble_exclusive_release(owner);}
    if(ble_exclusive_owner()!=owner){lines.close();phase=Phase::Idle;}
}
bool ble_inspect_next(BleInspectLine& line){return lines.receive(line);}
BleInspectStatus ble_inspect_status(){
    switch(phase.load()){
        case Phase::Idle:return BleInspectStatus::Idle;
        case Phase::Connecting:return BleInspectStatus::Connecting;
        case Phase::Complete:return BleInspectStatus::Complete;
        case Phase::Failed:return BleInspectStatus::Failed;
        case Phase::Cancelled:return BleInspectStatus::Cancelled;
        default:return BleInspectStatus::Discovering;
    }
}
bool ble_inspect_truncated(){return truncated;}
