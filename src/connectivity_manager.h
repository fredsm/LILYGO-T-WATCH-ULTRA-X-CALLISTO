#pragma once
#include "phone_gateway_protocol.h"
#include <stdint.h>

// Root connectivity selection, independent of radio power/Internet policy.
// Actual requests must acquire the appropriate transport/owner and authorization.
// The phone route is ready only when it offers the bounded relay protocol.
enum class ConnectivityScope:uint8_t { Internet, LocalNetwork };
enum class ConnectivityGateway:uint8_t { None, Wifi, BlePhone };
enum class ConnectivityReadiness:uint8_t { Ready, InternetDisabled, RadioSuspended,
    Busy, NoGateway, WaitingForPhone, PhoneStatusUnknown, PhoneNoInternet, PhoneRelayUnavailable };
struct ConnectivityRoute {
    ConnectivityGateway gateway=ConnectivityGateway::None;
    ConnectivityReadiness readiness=ConnectivityReadiness::NoGateway;
    constexpr bool usable()const{return readiness==ConnectivityReadiness::Ready&&gateway!=ConnectivityGateway::None;}
};
struct ConnectivityInputs {
    bool internet=false,suspended=false,busy=false;
    bool wifi_allowed=false,wifi_connected=false,ble_allowed=false,phone_enabled=false;
    uint32_t phone_generation=0;
    uint16_t phone_frame_limit=0;
    bool phone_fresh=false;
    phone_gateway::State phone_state=phone_gateway::State::Offline;
    phone_gateway::Snapshot phone{};
};
// Pure policy; no start/stop, credential lookup, DNS or driver access.
ConnectivityRoute connectivity_select(ConnectivityScope scope,const ConnectivityInputs& inputs);
struct ConnectivityStatus {
    ConnectivityRoute internet,local;
    bool phone_fresh=false;
    uint32_t phone_generation=0;
    phone_gateway::State phone_state=phone_gateway::State::Offline;
    phone_gateway::Snapshot phone{};
};
// UI-owned, called once after the BLE Smart Link Manager tick. The only
// application record consumer for the negotiated GatewayServices feature.
void connectivity_manager_tick();
ConnectivityStatus connectivity_manager_status();
bool connectivity_manager_refresh_phone();
uint32_t connectivity_manager_reserve_https(const char* tool,const char* host);
const char* connectivity_route_name(ConnectivityRoute route);
const char* connectivity_phone_name(const ConnectivityStatus& status);
