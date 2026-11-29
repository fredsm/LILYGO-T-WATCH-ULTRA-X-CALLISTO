#pragma once
#include "resources.h"
#include <twatch/events.h>
#include <array>

namespace twatch::sdk {
// Value queue, serialized by dispatcher. Host sources only; apps do not
// forge events. Coalesced updates cannot occupy reserved edge capacity.
class Events {
public:
    static constexpr unsigned capacity = 32;
    static constexpr unsigned owner_limit = 12;
    explicit Events(const OwnerRegistry& owners) : owners_(owners) {}
    tw_status enqueue(tw_owner, const tw_event&, bool coalesce);
    tw_status take(tw_owner, tw_event&, bool background_only = false);
    tw_status subscribe(tw_owner, tw_event_kind, bool enabled);
    void publish(tw_event_kind, int32_t value, uint64_t now);
    void clear(tw_owner);
    void clear_subject(tw_owner, tw_handle);
    void clear_input(tw_owner);
    void clear_foreground(tw_owner);
    bool has_background(tw_owner) const;
    unsigned pending() const { return count_; }
private:
    struct Envelope { tw_owner owner{}; tw_event event{}; bool coalesced=false; };
    struct Subscription { tw_owner owner{}; uint32_t mask=0; };
    const OwnerRegistry& owners_;
    std::array<Envelope, capacity> queue_{};
    std::array<Subscription, OwnerRegistry::capacity> subscriptions_{};
    unsigned count_=0;

    void erase(unsigned i);
};

class Timers {
public:
    static constexpr unsigned capacity = 16;
    static constexpr unsigned per_owner = 8;
    Timers(const OwnerRegistry& owners, Resources& resources, Events& events)
        : owners_(owners), resources_(resources), events_(events) {}
    tw_status start(tw_owner, const tw_timer_spec&, uint64_t now, tw_handle&);
    tw_status cancel(tw_owner, tw_handle);
    void tick(uint64_t now, bool foreground_available, tw_owner foreground);
    // Returns UINT64_MAX if no eligible timer; dispatcher sleeps until next work.
    uint64_t next_deadline(bool foreground_available, tw_owner foreground) const;
    void clear(tw_owner);
    void clear_foreground(tw_owner);
    bool has_background(tw_owner) const;
private:
    struct Timer { tw_owner owner{}; tw_handle handle{}; uint64_t due=0;
                   uint32_t interval=0; bool background=false; };
    bool eligible(const Timer&, bool, tw_owner) const;
    const OwnerRegistry& owners_;
    Resources& resources_;
    Events& events_;
    std::array<Timer, capacity> timers_{};
};
} // namespace twatch::sdk
