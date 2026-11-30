#pragma once
#include "owner_registry.h"
#include "validation.h"
#include <array>
#include <limits>

namespace twatch::sdk {
// One typed handle namespace prevents widget/timer/request collisions.
// No dynamic allocation, no raw pointers in public handles. Dispatcher-only.
enum class ResourceKind : uint8_t { Widget, Timer, Request, Memory };
class Resources {
public:
    static constexpr unsigned capacity = 80;
    static constexpr unsigned per_owner = 64;
    explicit Resources(const OwnerRegistry& owners) : owners_(owners) {}
    Resources(const Resources&) = delete;
    Resources& operator=(const Resources&) = delete;
    tw_status allocate(tw_owner owner, ResourceKind kind, tw_handle& out) {
        out = {};
        auto rc = owners_.authorize(owner, 0);
        if (rc != TW_OK) return rc;
        unsigned used = 0;
        for (const auto& e : entries_) if (e.live && same(e.owner, owner)) ++used;
        if (used >= per_owner) return TW_LIMIT;
        for (unsigned i = 0; i < capacity; ++i) {
            auto& e = entries_[i];
            if (e.live || e.generation == std::numeric_limits<uint32_t>::max()) continue;
            e.owner = owner; e.kind = kind; e.live = true;
            out = {i + 1, ++e.generation};
            return TW_OK;
        }
        return TW_LIMIT;
    }
    tw_status check(tw_owner owner, tw_handle h, ResourceKind kind) const {
        auto rc = owners_.authorize(owner, 0);
        if (rc != TW_OK) return rc;
        if (!h.slot || h.slot > capacity || !h.generation) return TW_STALE;
        const auto& e = entries_[h.slot - 1];
        if (!e.live || e.generation != h.generation) return TW_STALE;
        if (!same(e.owner, owner)) return TW_DENIED;
        return e.kind == kind ? TW_OK : TW_INVALID;
    }
    tw_status release(tw_owner owner, tw_handle h, ResourceKind kind) {
        auto rc = check(owner, h, kind);
        if (rc == TW_OK) entries_[h.slot - 1].live = false;
        return rc;
    }
    // Internal cleanup after begin_stop; resource-specific cleanup occurs first.
    void release_owner(tw_owner owner) {
        for (auto& e : entries_) if (e.live && same(e.owner, owner)) e.live = false;
    }
private:
    struct Entry { tw_owner owner{}; uint32_t generation=0; ResourceKind kind=ResourceKind::Widget; bool live=false; };
    const OwnerRegistry& owners_;
    std::array<Entry, capacity> entries_{};
};
} // namespace twatch::sdk
