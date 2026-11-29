#ifdef NDEBUG
#undef NDEBUG
#endif
#include "owner_registry.h"
#include <cassert>
#include <cstdio>
#include <string>
using twatch::sdk::OwnerRegistry;

int main() {
    OwnerRegistry registry;
    tw_owner owner{}, other{}, result{};
    tw_identity identity{};
    assert(registry.authorize({}, 0) == TW_STALE);
    assert(registry.activate("example.test", "dashboard",
        TW_PERM_POWER_READ | TW_PERM_NETWORK_HTTPS,
        TW_PERM_POWER_READ | TW_PERM_STORAGE_PRIVATE, owner) == TW_OK);
    assert(registry.identity(owner, identity) == TW_OK);
    assert(std::string(identity.package_id) == "example.test");
    assert(std::string(identity.tool_id) == "dashboard");
    assert(identity.granted == TW_PERM_POWER_READ);
    assert(registry.authorize(owner, TW_PERM_POWER_READ) == TW_OK);
    assert(registry.authorize(owner, TW_PERM_NETWORK_HTTPS) == TW_DENIED);
    assert(registry.authorize(owner, TW_PERM_STORAGE_PRIVATE) == TW_DENIED);
    assert(registry.authorize(owner, UINT32_C(1) << 31) == TW_INVALID);
    assert(registry.activate("example.test", "dashboard", 0, 0, result) == TW_BUSY);
    assert(!result.slot);
    assert(registry.activate("example.test", "other", TW_PERM_NETWORK_HTTPS,
        TW_PERM_NETWORK_HTTPS, other) == TW_OK);
    assert(registry.authorize(other, TW_PERM_NETWORK_HTTPS) == TW_OK);
    assert(registry.authorize(other, TW_PERM_POWER_READ) == TW_DENIED);
    assert(registry.retire(owner) == TW_BUSY);
    assert(registry.begin_stop(owner) == TW_OK);
    assert(registry.authorize(owner, 0) == TW_CANCELLED);
    assert(registry.identity(owner, identity) == TW_CANCELLED);
    assert(!identity.owner.slot);
    assert(registry.activate("example.test", "dashboard", 0, 0, result) == TW_BUSY);
    assert(registry.retire(owner) == TW_OK);
    assert(registry.authorize(owner, 0) == TW_STALE);
    assert(registry.activate("example.test", "dashboard", 0, 0, result) == TW_OK);
    assert(result.slot == owner.slot && result.generation != owner.generation);
    assert(registry.authorize(owner, 0) == TW_STALE);
    assert(registry.retire(owner) == TW_STALE);
    assert(registry.authorize(result, 0) == TW_OK);
    assert(registry.begin_stop(result) == TW_OK);
    assert(registry.retire(result) == TW_OK);
    assert(registry.begin_stop(other) == TW_OK);
    assert(registry.retire(other) == TW_OK);
    for (const char* id : {"no-dot", "a..b", "a.b.", "A.b", "con.b", "a-.b", "a.b--c"}) {
        assert(registry.activate(id, "tool", 0, 0, result) == TW_INVALID);
    }
    for (const char* id : {"../tool", "nul", "Tool", "one--two", "x-", ""}) {
        assert(registry.activate("example.test", id, 0, 0, result) == TW_INVALID);
    }
    assert(registry.activate("example.test", "tool", 1u<<31, 0, result) == TW_INVALID);
    tw_owner tokens[OwnerRegistry::capacity]{};
    for (unsigned i = 0; i < OwnerRegistry::capacity; ++i)
        assert(registry.activate("example.test", "tool-" + std::to_string(i),
                                 0, 0, tokens[i]) == TW_OK);
    assert(registry.activate("example.test", "overflow", 0, 0, result) == TW_LIMIT);
    for (auto token : tokens) {
        assert(registry.begin_stop(token) == TW_OK);
        assert(registry.retire(token) == TW_OK);
    }
    for (unsigned i = 0; i < 1000; ++i) {
        assert(registry.activate("example.test", "repeated", 0, 0, result) == TW_OK);
        assert(registry.begin_stop(result) == TW_OK);
        assert(registry.retire(result) == TW_OK);
        assert(registry.authorize(result, 0) == TW_STALE);
    }
    puts("SDK owner registry and lifecycle/permission guards: PASS");
}
