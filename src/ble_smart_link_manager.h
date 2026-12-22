#pragma once
#include <stdint.h>
#include "ble_smart_link_protocol.h"
#include "ble_link_power.h"

// Stage 4: one locally enrolled, authenticated SC bond. The application
// stores a versioned digest, not an address, name, raw bond key or service grant.
// All calls are UI-owned; credentials are never consulted from an ATT callback.
enum class SmartLinkTrust:uint8_t { Empty, Trusted, Unavailable };
struct SmartLinkBond {uint8_t digest[32]{};};
SmartLinkTrust smart_link_manager_trust();
bool smart_link_manager_enroll();
bool smart_link_manager_connect(); // foreground trusted duplex test only
bool smart_link_manager_forget();  // revokes application trust, not OS/HID bonds

// Persistent background mode is a separate, durable local opt-in.
enum class SmartLinkState:uint8_t { Disabled, Waiting, Advertising, Securing, Negotiating, Online, Backoff, Paused, Stopping, StorageError };
struct SmartLinkStatus {
    SmartLinkState state=SmartLinkState::Disabled;
    bool enabled=false;
    uint32_t generation=0,attempts=0,reconnects=0,retry_ms=0;
    smart_link::Transport transport=smart_link::Transport::None;
    BleInterval interval=BleInterval::Unknown;
    uint16_t features=0,frame_limit=0;
};
bool smart_link_manager_enabled();
bool smart_link_manager_set_enabled(bool enabled);
void smart_link_manager_tick(bool allow_setup,bool setup_visible);
bool smart_link_manager_yield();
bool smart_link_manager_wifi_yieldable(); // only background claim, no manual/scan owner
bool smart_link_manager_running();
void smart_link_manager_stop_task();
SmartLinkStatus smart_link_manager_status();
const char* smart_link_state_name(SmartLinkState state);
// Service-session token is valid only after the application probe reply.
// Transport-level helpers remain private to the adapter/diagnostic paths.
uint32_t smart_link_manager_session();
bool smart_link_manager_can_send(uint32_t session);
bool smart_link_manager_frame_pending(uint32_t session); // hint only; receive revalidates
bool smart_link_manager_send(uint32_t session,const uint8_t* data,size_t size);
bool smart_link_manager_receive(uint32_t session,smart_link::Frame& out);

// GATT adapter only: supplied by the authenticated bond reader, never from
// phone payloads. Store only after the local TrustApproval confirmation.
bool smart_link_trust_matches(const SmartLinkBond& bond,bool require_enabled=false);
bool smart_link_trust_save_verified(const SmartLinkBond& bond);

#ifdef TWATCH_SIMULATOR
void smart_link_manager_sim_fail_storage(bool read,bool write);
void smart_link_manager_sim_corrupt();
void smart_link_manager_sim_reload(); // simulate boot-time reload with no active session
#endif
