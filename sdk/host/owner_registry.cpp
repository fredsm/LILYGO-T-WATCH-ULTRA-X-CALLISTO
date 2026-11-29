#include "owner_registry.h"
#include <cstring>
#include <limits>

namespace twatch::sdk {
namespace {
bool letter(char c) { return c >= 'a' && c <= 'z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool segment(std::string_view id) {
    if (id.empty() || !letter(id.front()) || id.back() == '-') return false;
    char prev = 0;
    for (char c : id) {
        if (!letter(c) && !digit(c) && c != '-') return false;
        if (c == '-' && prev == '-') return false;
        prev = c;
    }
    return true;
}
bool reserved(std::string_view s) {
    if (s == "con" || s == "prn" || s == "aux" || s == "nul") return true;
    return s.size() == 4 && (s.substr(0, 3) == "com" || s.substr(0, 3) == "lpt") &&
           s[3] >= '1' && s[3] <= '9';
}
bool package_valid(std::string_view id) {
    if (id.size() > TW_PACKAGE_ID_MAX) return false;
    const auto first = id.find('.');
    if (first == id.npos || reserved(id.substr(0, first))) return false;
    while (true) {
        auto dot = id.find('.');
        if (!segment(id.substr(0, dot))) return false;
        if (dot == id.npos) return true;
        id.remove_prefix(dot + 1);
    }
}
bool tool_valid(std::string_view id) {
    return id.size() <= TW_TOOL_ID_MAX && segment(id) && !reserved(id);
}
} // namespace

const OwnerRegistry::Entry* OwnerRegistry::find(tw_owner owner) const {
    if (!owner.slot || owner.slot > entries_.size() || !owner.generation) return nullptr;
    const Entry& entry = entries_[owner.slot - 1];
    if (entry.generation != owner.generation ||
        (entry.state != State::Active && entry.state != State::Stopping)) return nullptr;
    return &entry;
}

OwnerRegistry::Entry* OwnerRegistry::find(tw_owner owner) {
    return const_cast<Entry*>(static_cast<const OwnerRegistry*>(this)->find(owner));
}

tw_status OwnerRegistry::activate(std::string_view package, std::string_view tool,
                                  tw_permissions requested, tw_permissions approved,
                                  tw_owner& result) {
    result = {};
    if (!package_valid(package) || !tool_valid(tool) ||
        ((requested | approved) & ~TW_PERM_ALL)) return TW_INVALID;
    // Do not grant permissions merely requested, or stale approvals not
    // requested by the current package version.
    for (const Entry& entry : entries_) {
        if ((entry.state == State::Active || entry.state == State::Stopping) &&
            package == entry.identity.package_id && tool == entry.identity.tool_id) return TW_BUSY;
    }
    for (unsigned i = 0; i < entries_.size(); ++i) {
        Entry& entry = entries_[i];
        if (entry.state != State::Free) continue;
        if (entry.generation == std::numeric_limits<uint32_t>::max()) {
            entry.state = State::Exhausted; // never wrap to an old token
            continue;
        }
        entry.identity = {};
        entry.identity.owner = {i + 1, ++entry.generation};
        entry.identity.granted = requested & approved;
        std::memcpy(entry.identity.package_id, package.data(), package.size());
        std::memcpy(entry.identity.tool_id, tool.data(), tool.size());
        entry.state = State::Active;
        result = entry.identity.owner;
        return TW_OK;
    }
    return TW_LIMIT;
}
tw_status OwnerRegistry::identity(tw_owner owner, tw_identity& result) const {
    result = {};
    const Entry* entry = find(owner);
    if (!entry) return TW_STALE;
    if (entry->state != State::Active) return TW_CANCELLED;
    result = entry->identity;
    return TW_OK;
}
tw_status OwnerRegistry::authorize(tw_owner owner, tw_permissions required) const {
    if (required & ~TW_PERM_ALL) return TW_INVALID;
    const Entry* entry = find(owner);
    if (!entry) return TW_STALE;
    if (entry->state != State::Active) return TW_CANCELLED;
    return (entry->identity.granted & required) == required ? TW_OK : TW_DENIED;
}
tw_status OwnerRegistry::begin_stop(tw_owner owner) {
    Entry* entry = find(owner);
    if (!entry) return TW_STALE;
    entry->state = State::Stopping;
    return TW_OK;
}
tw_status OwnerRegistry::retire(tw_owner owner) {
    Entry* entry = find(owner);
    if (!entry) return TW_STALE;
    if (entry->state != State::Stopping) return TW_BUSY;
    entry->identity = {};
    entry->state = State::Free;
    return TW_OK;
}
} // namespace twatch::sdk
