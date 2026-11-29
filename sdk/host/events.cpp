#include "events.h"
#include <algorithm>
#include <limits>

namespace twatch::sdk {
namespace {
tw_permissions event_permission(tw_event_kind kind) {
    switch (kind) {
        case TW_EVENT_BATTERY: return TW_PERM_POWER_READ;
        case TW_EVENT_TIME: return TW_PERM_TIME_READ;
        case TW_EVENT_GPS: return TW_PERM_GPS_READ;
        default: return 0;
    }
}
constexpr uint64_t NEVER = std::numeric_limits<uint64_t>::max();
constexpr uint32_t MAX_MS = 86400000;
bool input(tw_event_kind k) { return k >= TW_EVENT_CLICK && k <= TW_EVENT_BACK; }
uint64_t after(uint64_t now, uint32_t delta) {
    return now >= NEVER - delta ? NEVER : now + delta;
}
}

void Events::erase(unsigned i) {
    for (unsigned j = i + 1; j < count_; ++j) queue_[j - 1] = queue_[j];
    queue_[--count_] = {};
}

tw_status Events::enqueue(tw_owner owner, const tw_event& event, bool coalesce) {
    auto rc = owners_.authorize(owner, 0);
    if (rc != TW_OK) return rc;
    if (event.kind < TW_EVENT_CLICK || event.kind > TW_EVENT_STORAGE ||
        (event.flags & ~TW_EVENT_BACKGROUND) || !valid_text(event.text, true)) return TW_INVALID;
    if(event.flags&TW_EVENT_BACKGROUND){
        if(event.kind!=TW_EVENT_TIMER&&event.kind!=TW_EVENT_STORAGE&&event.kind!=TW_EVENT_NETWORK)return TW_INVALID;
        rc=owners_.authorize(owner,TW_PERM_BACKGROUND);
        if(rc!=TW_OK)return rc;
    }
    unsigned own = 0;
    for (unsigned i = 0; i < count_; ++i) {
        auto& q = queue_[i];
        if (!same(q.owner, owner)) continue;
        ++own;
        if (coalesce && q.coalesced && q.event.kind == event.kind &&
            same(q.event.subject, event.subject)) {
            q.event = event; q.event.text = copy_text(event.text);
            return TW_OK;
        }
    }
    if (count_ >= capacity || own >= owner_limit ||
        (coalesce && (count_ >= capacity - 8 || own >= owner_limit - 4))) return TW_BUSY;
    queue_[count_] = {owner, event, coalesce};
    queue_[count_++].event.text = copy_text(event.text);
    return TW_OK;
}
tw_status Events::take(tw_owner owner, tw_event& result, bool background_only) {
    result = {};
    auto rc = owners_.authorize(owner, 0);
    if (rc != TW_OK) return rc;
    for (unsigned i = 0; i < count_; ++i) {
        if (same(owner, queue_[i].owner) && (!background_only || (queue_[i].event.flags & TW_EVENT_BACKGROUND))) { result = queue_[i].event; erase(i); return TW_OK; }
    }
    return TW_NOT_FOUND;
}
tw_status Events::subscribe(tw_owner owner, tw_event_kind kind, bool enabled) {
    const auto required = event_permission(kind);
    if (!required) return TW_INVALID;
    auto rc = owners_.authorize(owner, required);
    if (rc != TW_OK) return rc;
    auto& s = subscriptions_[owner.slot - 1];
    if (!same(s.owner, owner)) s = {owner, 0};
    const auto bit = uint32_t(1) << kind;
    if (enabled) s.mask |= bit;
    else {
        s.mask &= ~bit;
        for (unsigned i = 0; i < count_;)
            if (same(owner, queue_[i].owner) && queue_[i].event.kind == kind) erase(i);
            else ++i;
    }
    return TW_OK;
}
void Events::publish(tw_event_kind kind, int32_t value, uint64_t now) {
    const auto required = event_permission(kind);
    if (!required) return;
    tw_event e{}; e.kind = kind; e.value = value; e.timestamp_ms = now;
    for (const auto& s : subscriptions_)
        if ((s.mask & (uint32_t(1) << kind)) && owners_.authorize(s.owner, required) == TW_OK)
            enqueue(s.owner, e, true);
}
void Events::clear(tw_owner owner) {
    for (auto& s : subscriptions_) if (same(s.owner, owner)) s = {};
    for (unsigned i = 0; i < count_;)
        if (same(owner, queue_[i].owner)) erase(i); else ++i;
}
void Events::clear_subject(tw_owner owner, tw_handle subject) {
    for (unsigned i = 0; i < count_;)
        if (same(owner, queue_[i].owner) && same(subject, queue_[i].event.subject)) erase(i); else ++i;
}
void Events::clear_input(tw_owner owner) {
    for (unsigned i = 0; i < count_;)
        if (same(owner, queue_[i].owner) && input(queue_[i].event.kind)) erase(i); else ++i;
}

bool Events::has_background(tw_owner owner) const {
    for(unsigned i=0;i<count_;++i)if(same(queue_[i].owner,owner)&&(queue_[i].event.flags&TW_EVENT_BACKGROUND))return true;
    return false;
}
void Events::clear_foreground(tw_owner owner) {
    for(auto& s:subscriptions_)if(same(s.owner,owner))s={};
    for(unsigned i=0;i<count_;)
        if(same(queue_[i].owner,owner)&&!(queue_[i].event.flags&TW_EVENT_BACKGROUND))erase(i);
        else ++i;
}

tw_status Timers::start(tw_owner owner, const tw_timer_spec& spec, uint64_t now, tw_handle& out) {
    out = {};
    if (spec.flags & ~TW_TIMER_BACKGROUND || spec.delay_ms < 50 || spec.delay_ms > MAX_MS ||
        (spec.interval_ms && (spec.interval_ms < 250 || spec.interval_ms > MAX_MS)) ||
        after(now, spec.delay_ms) == NEVER) return TW_INVALID;
    const bool bg = (spec.flags & TW_TIMER_BACKGROUND) != 0;
    auto rc = owners_.authorize(owner, bg ? TW_PERM_BACKGROUND : 0);
    if(rc==TW_OK&&bg&&(spec.delay_ms<1000||(spec.interval_ms&&spec.interval_ms<1000)))return TW_INVALID;
    if (rc != TW_OK) return rc;
    unsigned count=0;
    for (const auto& t : timers_) if (!empty(t.handle) && same(t.owner, owner)) ++count;
    if (count >= per_owner) return TW_LIMIT;
    for (auto& t : timers_) {
        if (!empty(t.handle)) continue;
        rc = resources_.allocate(owner, ResourceKind::Timer, out);
        if (rc != TW_OK) return rc;
        t = {owner, out, now + spec.delay_ms, spec.interval_ms, bg};
        return TW_OK;
    }
    return TW_LIMIT;
}
tw_status Timers::cancel(tw_owner owner, tw_handle h) {
    auto rc = resources_.check(owner, h, ResourceKind::Timer);
    if (rc != TW_OK) return rc;
    for (auto& t : timers_) if (same(t.handle, h)) {
        events_.clear_subject(owner, h);
        resources_.release(owner, h, ResourceKind::Timer);
        t = {}; return TW_OK;
    }
    return TW_STALE;
}
bool Timers::eligible(const Timer& t, bool available, tw_owner fg) const {
    return !empty(t.handle) && owners_.authorize(t.owner, t.background ? TW_PERM_BACKGROUND : 0) == TW_OK &&
           (t.background || (available && same(t.owner, fg)));
}
void Timers::tick(uint64_t now, bool available, tw_owner fg) {
    for (auto& t : timers_) {
        if (!eligible(t, available, fg) || now < t.due || t.due == NEVER) continue;
        tw_event e{}; e.kind = TW_EVENT_TIMER; e.flags = t.background ? TW_EVENT_BACKGROUND : 0; e.timestamp_ms = now; e.subject = t.handle;
        if (events_.enqueue(t.owner, e, t.interval != 0) != TW_OK) {
            t.due = after(now, 100); // bounded retry, no busy wait
            continue;
        }
        if (t.interval) t.due = after(now, t.interval);
        else { resources_.release(t.owner, t.handle, ResourceKind::Timer); t = {}; }
    }
}
uint64_t Timers::next_deadline(bool available, tw_owner fg) const {
    uint64_t result = NEVER;
    for (const auto& t : timers_) if (eligible(t, available, fg)) result = std::min(result, t.due);
    return result;
}
bool Timers::has_background(tw_owner owner) const {
    for(auto& t:timers_)if(!empty(t.handle)&&same(t.owner,owner)&&t.background)return true;
    return false;
}
void Timers::clear_foreground(tw_owner owner) {
    for(auto& t:timers_)if(same(t.owner,owner)&&!t.background&&!empty(t.handle)){
        events_.clear_subject(owner,t.handle);resources_.release(owner,t.handle,ResourceKind::Timer);t={};
    }
}
void Timers::clear(tw_owner owner) {
    for (auto& t : timers_) if (same(owner, t.owner)) t = {};
}
} // namespace twatch::sdk
