#include "connectivity_manager.h"
#include "phone_relay.h"
#include "ble_smart_link_manager.h"
#include "radio_manager.h"
#include "radio_control.h"
#include "network_access.h"
#include "wifi_manager.h"
#include <Arduino.h>

namespace {
phone_gateway::SnapshotExchange exchange;
bool phone_available(uint32_t generation){
    if(!generation||radio_control_driver_busy()||radio_manager_stats().suspended||
       !radio_mode_allows(RadioKind::Bluetooth))return false;
    return smart_link_manager_session()==generation;
}
}

ConnectivityRoute connectivity_select(ConnectivityScope scope,const ConnectivityInputs& in){
    using G=ConnectivityGateway;using R=ConnectivityReadiness;
    if(scope==ConnectivityScope::Internet&&!in.internet)return {G::None,R::InternetDisabled};
    if(in.suspended)return {G::None,R::RadioSuspended};
    if(in.busy)return {G::None,R::Busy};
    // Reuse an existing permitted station. Do not power on Wi-Fi, disconnect
    // a phone, or use phone-side LAN access to replace a local watch subnet.
    if(in.wifi_allowed&&in.wifi_connected)return {G::Wifi,R::Ready};
    if(scope==ConnectivityScope::LocalNetwork)return {G::None,R::NoGateway};
    if(!in.ble_allowed||!in.phone_enabled)return {G::None,R::NoGateway};
    if(!in.phone_generation)return {G::None,R::WaitingForPhone};
    if(!in.phone_fresh)return {G::None,in.phone_state==phone_gateway::State::Unsupported?
        R::PhoneRelayUnavailable:R::PhoneStatusUnknown};
    if(!(in.phone.network&phone_gateway::Validated))return {G::None,R::PhoneNoInternet};
    if(!(in.phone.services&phone_gateway::TcpRelay))return {G::None,R::PhoneRelayUnavailable};
    if(in.phone_frame_limit<phone_relay::min_frame)return {G::None,R::PhoneRelayUnavailable};
    return {G::BlePhone,R::Ready};
}

void connectivity_manager_tick(){
    if(radio_control_driver_busy()||radio_manager_stats().suspended){phone_relay_block();return;}
    const auto now=millis();
    // The immediately preceding Smart Link tick has already verified the
    // session. Use its UI-owned snapshot for scheduling; actual send/receive
    // and route reads independently recheck the live generation/security.
    const auto s=smart_link_manager_status();
    const auto generation=s.enabled&&s.state==SmartLinkState::Online&&
        radio_mode_allows(RadioKind::Bluetooth)?s.generation:0;
    if(generation!=exchange.generation()){
        const bool supported=generation&&s.generation==generation&&
            (s.features&smart_link::GatewayServices)&&s.frame_limit>=phone_gateway::min_frame_bytes;
        exchange.begin(generation,supported,now);
    }
    const auto snap=exchange.snapshot();
    phone_relay_tick(generation,network_access_enabled()&&exchange.state()==phone_gateway::State::Ready&&
        (snap.network&phone_gateway::Validated)&&(snap.services&phone_gateway::TcpRelay),now);
    if(!generation||!exchange.supported())return;
    exchange.tick(now);
    // Send a request only once. A rejected enqueue has not transmitted
    // anything; retain the same request until the bounded queue deadline.
    uint8_t request[phone_gateway::header_bytes]{};
    const auto n=exchange.request(request,sizeof(request));
    if(n&&smart_link_manager_send(generation,request,n))
        exchange.sent();
    // One record per UI pass; never loop on peer traffic or invoke a service
    // based on a phone-originated request. Other service dispatch is future.
    if(smart_link_manager_frame_pending(generation)){
        smart_link::Frame frame{};
        if(smart_link_manager_receive(generation,frame)){
            phone_gateway::Header h{};
            if(phone_gateway::decode(frame.bytes,frame.length,h)&&h.service==phone_relay::service)
                phone_relay_receive(frame.bytes,frame.length);
            else exchange.receive(frame.bytes,frame.length,now);
        }
    }
}

ConnectivityStatus connectivity_manager_status(){
    ConnectivityInputs in{};
    in.internet=network_access_enabled();
    in.suspended=radio_manager_stats().suspended;
    const bool switching=radio_control_driver_busy();
    in.busy=switching||radio_job_busy()||radio_session_active()!=RadioSession::None;
    in.wifi_allowed=radio_mode_allows(RadioKind::Wifi);
    in.ble_allowed=radio_mode_allows(RadioKind::Bluetooth);
    if(!in.suspended&&!switching){
        in.wifi_connected=in.wifi_allowed&&wifi_manager_powered()&&wifi_manager_connected();
        in.phone_enabled=in.ble_allowed&&smart_link_manager_enabled();
        if(in.phone_enabled&&phone_available(exchange.generation())){
            in.phone_generation=exchange.generation();in.phone_frame_limit=smart_link_manager_status().frame_limit;
            in.phone_state=exchange.state();in.phone_fresh=exchange.fresh(millis());
            if(in.phone_fresh)in.phone=exchange.snapshot();
        }
    }
    return {connectivity_select(ConnectivityScope::Internet,in),connectivity_select(ConnectivityScope::LocalNetwork,in),
        in.phone_fresh,in.phone_generation,in.phone_state,in.phone};
}
uint32_t connectivity_manager_reserve_https(const char* tool,const char* host){
    auto status=connectivity_manager_status();
    if(!status.internet.usable()||status.internet.gateway!=ConnectivityGateway::BlePhone||
       !phone_relay::public_host(host)||!network_access_external(tool,host,"HTTPS"))return 0;
    if(std::strlen(host)>smart_link_manager_status().frame_limit-phone_gateway::header_bytes)return 0;
    return phone_relay_reserve(status.phone_generation,smart_link_manager_status().frame_limit);
}
bool connectivity_manager_refresh_phone(){
    return !phone_relay_busy()&&phone_available(exchange.generation())&&exchange.refresh(millis());
}
const char* connectivity_route_name(ConnectivityRoute route){
    using R=ConnectivityReadiness;
    switch(route.readiness){
        case R::Ready:return route.gateway==ConnectivityGateway::Wifi?"WiFi":"Phone";
        case R::InternetDisabled:return "Internet OFF";
        case R::RadioSuspended:return "Suspended";
        case R::Busy:return "Radio busy";
        case R::WaitingForPhone:return "Waiting for phone";
        case R::PhoneStatusUnknown:return "Phone status unknown";
        case R::PhoneNoInternet:return "Phone Internet unavailable";
        case R::PhoneRelayUnavailable:return "Phone relay not offered";
        default:return "No gateway";
    }
}
const char* connectivity_phone_name(const ConnectivityStatus& s){
    using S=phone_gateway::State;
    if(!s.phone_generation)return "Phone disconnected";
    if(s.phone_state==S::Unsupported)return "Phone services unavailable";
    if(s.phone_state==S::Queued||s.phone_state==S::Awaiting)return "Checking phone network";
    if(s.phone_state==S::Denied)return "Phone status denied";
    if(s.phone_state==S::TimedOut)return "Phone status timed out";
    if(s.phone_state==S::ProtocolError)return "Phone protocol error";
    if(s.phone_state==S::Failed)return "Phone status failed";
    if(!s.phone_fresh)return "Phone network unknown";
    if(!(s.phone.network&phone_gateway::Validated))return "Phone Internet unavailable";
    if((s.phone.network&phone_gateway::Cellular)&&(s.phone.network&phone_gateway::Wifi))return "Phone: WiFi / cellular";
    if(s.phone.network&phone_gateway::Cellular)return "Phone: mobile data";
    if(s.phone.network&phone_gateway::Wifi)return "Phone: WiFi";
    return "Phone: Internet available";
}
