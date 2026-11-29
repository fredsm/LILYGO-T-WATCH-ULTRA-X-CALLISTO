#pragma once
#include "ui.h"
#include "requests.h"
#include "snapshots.h"

namespace twatch::sdk {
// Composition root for portable contract tests. All methods and components
// are dispatcher-owned; production adapter must serialize cross-core mailboxes.
class Runtime {
public:
    explicit Runtime(NetworkPolicy policy = nullptr) :
        resources(owners), events(owners), timers(owners, resources, events),
        ui(owners, resources, events), requests(owners, resources, events, policy), snapshots(owners) {}
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    OwnerRegistry owners;
    Resources resources;
    Events events;
    Timers timers;
    Ui ui;
    Requests requests;
    Snapshots snapshots;
    tw_status take_event(tw_owner owner, tw_event& out) {
        out = {};
        const bool foreground = ui.foreground_available() && same(ui.foreground(),owner);
        auto rc = owners.authorize(owner,foreground ? 0 : TW_PERM_BACKGROUND);
        if (rc != TW_OK) return rc;
        rc = events.take(owner,out,!foreground);
        requests.notify(); // retry completed results after queue space returns
        return rc;
    }
    tw_status next_job(uint64_t now, RequestJob& out) { return requests.next(ui.foreground_available(),ui.foreground(),now,out); }
    tw_status begin_stop(tw_owner owner) {
        auto rc = owners.begin_stop(owner);
        if (rc != TW_OK) return rc;
        timers.clear(owner); requests.stop(owner); events.clear(owner);
        if (ui.cleanup_pending(owner)) ui.begin_cleanup(owner);
        return TW_OK;
    }
    // native/async workers must acknowledge quiescence separately. A boolean
    // is a host-owned assertion, not a claim accepted from an extension.
    tw_status finish_stop(tw_owner owner, bool workers_quiescent) {
        if (owners.authorize(owner, 0) != TW_CANCELLED) return TW_STALE;
        if (!workers_quiescent || !requests.quiescent(owner) || ui.cleanup_pending(owner)) return TW_BUSY;
        resources.release_owner(owner);
        return owners.retire(owner);
    }
    void tick(uint64_t now) { timers.tick(now, ui.foreground_available(), ui.foreground()); }
    uint64_t next_deadline() const { return timers.next_deadline(ui.foreground_available(), ui.foreground()); }
};
} // namespace twatch::sdk
