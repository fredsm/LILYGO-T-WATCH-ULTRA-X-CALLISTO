#pragma once
#include <stdint.h>

// Stage 4A-C: one locally enrolled, authenticated SC bond. The application
// stores a versioned digest, not an address, name, raw bond key or service grant.
// All calls are UI-owned; credentials are never consulted from an ATT callback.
enum class SmartLinkTrust:uint8_t { Empty, Trusted, Unavailable };
struct SmartLinkBond {uint8_t digest[32]{};};
SmartLinkTrust smart_link_manager_trust();
bool smart_link_manager_enroll();
bool smart_link_manager_connect(); // foreground trusted duplex test only
bool smart_link_manager_forget();  // revokes application trust, not OS/HID bonds

// GATT adapter only: supplied by the authenticated bond reader, never from
// phone payloads. Store only after the local TrustApproval confirmation.
bool smart_link_trust_matches(const SmartLinkBond& bond);
bool smart_link_trust_save_verified(const SmartLinkBond& bond);

#ifdef TWATCH_SIMULATOR
void smart_link_manager_sim_fail_storage(bool read,bool write);
void smart_link_manager_sim_corrupt();
#endif
