#pragma once
#include <twatch/sdk.h>
#include <array>
#include <string_view>

namespace twatch::sdk {
// Portable owner-task-only contract prototype. No background thread may
// mutate/read it concurrently. The runtime manager will serialize requests
// and publish immutable value snapshots to worker queues.
class OwnerRegistry {
public:
    static constexpr unsigned capacity = 8;
    OwnerRegistry() = default;
    OwnerRegistry(const OwnerRegistry&) = delete;
    OwnerRegistry& operator=(const OwnerRegistry&) = delete;
    // The manager supplies canonical IDs and persisted host-approved grants.
    // This does not install/launch a package or make any permission decision.
    tw_status activate(std::string_view package, std::string_view tool,
                       tw_permissions requested, tw_permissions approved,
                       tw_owner& result);
    tw_status identity(tw_owner owner, tw_identity& result) const;
    // required==0 still checks that an owner is active.
    tw_status authorize(tw_owner owner, tw_permissions required) const;
    // Stop rejects new requests immediately. Retire only after async work,
    // UI and native execution are known to be quiescent.
    tw_status begin_stop(tw_owner owner);
    tw_status retire(tw_owner owner);
private:
    enum class State : uint8_t { Free, Active, Stopping, Exhausted };
    struct Entry {
        State state = State::Free;
        uint32_t generation = 0;
        tw_identity identity{};
    };
    std::array<Entry, capacity> entries_{};
    Entry* find(tw_owner owner);
    const Entry* find(tw_owner owner) const;
};
} // namespace twatch::sdk
