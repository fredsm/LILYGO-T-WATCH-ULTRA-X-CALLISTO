#pragma once
#include <stdint.h>
#include <stddef.h>
#include "ble_smart_link_protocol.h"

// Temporary, explicit Stage 2 setup/test session, not the Stage 4 trusted
// phone manager. No payloads, permanent advertising or automatic reconnect.
enum class SmartGattState:uint8_t { Idle, Advertising, Securing, Compare, Confirming,
    BondApproval, Ready, Stopping, Ended };
enum class SmartGattEnd:uint8_t { None, Cancelled, Timeout, Disconnected, Rejected,
    Security, Busy, Driver, ContextLost };
struct SmartGattSnapshot {
    SmartGattState state=SmartGattState::Idle;
    SmartGattEnd end=SmartGattEnd::None;
    uint32_t generation=0,number=0,remaining_ms=0;
};
// All lifecycle, confirmation and tick calls are UI-owned. allow_ui means
// the local, unlocked, visible pairing UI is still entitled to proceed.
bool smart_gatt_start();
void smart_gatt_stop();
void smart_gatt_tick(bool allow_ui);
bool smart_gatt_confirm(uint32_t generation,uint32_t number,bool accept);
SmartGattSnapshot smart_gatt_snapshot();
bool smart_gatt_active();
bool smart_gatt_connected();
// Same access gate used by the real GATT capability reader and simulator.
bool smart_gatt_capabilities(uint16_t handle,uint8_t (&out)[smart_link::capability_bytes]);

#ifdef TWATCH_SIMULATOR
// Host-side fixture events; no real connections / keys in the simulator.
void smart_gatt_sim_connect(uint16_t handle);
void smart_gatt_sim_compare(uint32_t number);
void smart_gatt_sim_security(bool authenticated,bool bonded,bool sc,uint8_t key_size=16);
void smart_gatt_sim_disconnect();
void smart_gatt_sim_fail_start(bool fail);
void smart_gatt_sim_unsupported_pairing();
#endif
