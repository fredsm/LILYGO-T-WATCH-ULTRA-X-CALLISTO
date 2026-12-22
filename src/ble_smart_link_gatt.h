#pragma once
#include <stdint.h>
#include <stddef.h>
#include "ble_smart_link_transport.h"
#include "ble_smart_link_coc.h"

// Temporary, explicit Stage 2 setup/test session, not the Stage 4 trusted
// phone manager. Diagnostic transport only, no services or automatic reconnect.
enum class SmartGattState:uint8_t { Idle, Advertising, Securing, Compare, Confirming,
    BondApproval, Ready, Stopping, Ended, TrustApproval };
enum class SmartGattEnd:uint8_t { None, Cancelled, Timeout, Disconnected, Rejected,
    Security, Busy, Driver, ContextLost, Protocol, TransportTimeout, IndicationFailed, SubscriptionLost, CocFailed, TrustSaved, TrustMismatch, TrustStorage };
enum class SmartGattPurpose:uint8_t { Diagnostic, RawTest, Enroll, TrustedTest, Persistent };
struct SmartGattDiagnostics {
    smart_link::TransportStats transport{};
    uint32_t busy_writes=0,rejected_writes=0;
    smart_link::CocStats coc{};
};
struct SmartGattSnapshot {
    SmartGattState state=SmartGattState::Idle;
    SmartGattEnd end=SmartGattEnd::None;
    uint32_t generation=0,number=0,remaining_ms=0;
    SmartGattDiagnostics diagnostics{};
    SmartGattPurpose purpose=SmartGattPurpose::Diagnostic;
};
// All lifecycle, confirmation and tick calls are UI-owned. allow_ui means
// the local, unlocked, visible pairing UI is still entitled to proceed.
// Default is the visible diagnostic echo. A future UI-owned service session
// may opt out of echo, but must negotiate DuplexRecords for independent TX.
bool smart_gatt_start(bool diagnostic_echo=true);
// Smart Link Manager only: enrollment and one foreground trusted test.
bool smart_gatt_start_managed(SmartGattPurpose purpose);
enum class SmartLinkIo:uint8_t { Accepted, WouldBlock, NotReady, Invalid };
// Generation-scoped, UI-only, bounded copy semantics; no wait for peer. Accepted
// means queued locally, NOT delivered to the peer/application.
bool smart_link_can_send(uint32_t generation);
SmartLinkIo smart_link_send(uint32_t generation,const uint8_t* data,size_t size);
SmartLinkIo smart_link_receive(uint32_t generation,smart_link::Frame& out);
void smart_gatt_stop();
void smart_gatt_tick(bool allow_ui);
bool smart_gatt_confirm(uint32_t generation,uint32_t number,bool accept);
SmartGattSnapshot smart_gatt_snapshot();
bool smart_gatt_active();
bool smart_gatt_connected();
bool smart_gatt_persistent();
uint16_t smart_gatt_link_handle(uint32_t generation);
bool smart_gatt_transfer_busy();
// UI-only cheap slot hint; does not authorize reading or expose data.
bool smart_gatt_frame_pending();
// Same access gate used by the real GATT capability reader and simulator.
bool smart_gatt_capabilities(uint16_t handle,uint8_t (&out)[smart_link::capability_bytes]);
enum class SmartGattWrite:uint8_t { Accepted, Unauthorized, NotReady, Invalid, Busy };

#ifdef TWATCH_SIMULATOR
// Host-side fixture events; no real connections / keys in the simulator.
void smart_gatt_sim_connect(uint16_t handle);
// Stable simulator bond identity/key generation, independent of ACL handle.
void smart_gatt_sim_bond(uint32_t identity,uint32_t key_revision,bool known=true);
void smart_gatt_sim_compare(uint32_t number);
void smart_gatt_sim_security(bool authenticated,bool bonded,bool sc,uint8_t key_size=16);
void smart_gatt_sim_disconnect();
void smart_gatt_sim_fail_start(bool fail);
void smart_gatt_sim_unsupported_pairing();
void smart_gatt_sim_subscribe(uint16_t handle,smart_link::Channel channel,bool enabled);
SmartGattWrite smart_gatt_sim_write(uint16_t handle,smart_link::Channel channel,const uint8_t* data,size_t size);
bool smart_gatt_sim_indication(smart_link::Packet& out);
void smart_gatt_sim_ack(uint16_t handle,smart_link::Channel channel,bool success=true);
void smart_gatt_sim_fail_indication(bool fail);
#endif
