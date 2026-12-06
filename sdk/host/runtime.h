#pragma once
#include "ui.h"
#include "requests.h"
#include "snapshots.h"
#include "memory_service.h"

namespace twatch::sdk {
// Composition root for portable contract tests. All methods and components
// are dispatcher-owned; production adapter must serialize cross-core mailboxes.
class Runtime {
public:
    explicit Runtime(NetworkPolicy policy = nullptr) :
        resources(owners), events(owners), timers(owners, resources, events),
        ui(owners, resources, events), requests(owners, resources, events, policy), snapshots(owners), memory(resources) {}
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    OwnerRegistry owners;
    Resources resources;
    Events events;
    Timers timers;
    Ui ui;
    Requests requests;
    Snapshots snapshots;
    MemoryService memory;
    bool foreground(tw_owner owner) const { return ui.foreground_available()&&same(ui.foreground(),owner); }
    bool background_work(tw_owner owner) const {
        return owners.authorize(owner,TW_PERM_BACKGROUND)==TW_OK&&
            (timers.has_background(owner)||requests.has_background(owner)||events.has_background(owner));
    }
    tw_status background_detach(tw_owner owner,bool host=false) {
        auto rc=ui.begin_background_cleanup(owner,host);
        if(rc!=TW_OK)return rc;
        timers.clear_foreground(owner);requests.stop_foreground(owner);events.clear_foreground(owner);
        return TW_OK;
    }
    tw_status start_timer(tw_owner owner,const tw_timer_spec& spec,uint64_t now,tw_handle& out) {
        out={};
        if(!foreground(owner)&&!(spec.flags&TW_TIMER_BACKGROUND))return TW_DENIED;
        return timers.start(owner,spec,now,out);
    }
    tw_status submit_request(tw_owner owner,const tw_request_spec& spec,uint64_t now,tw_handle& out,const tw_http_headers& headers={}) {
        out={};
        if(!foreground(owner)&&!(spec.flags&TW_REQUEST_BACKGROUND))return TW_DENIED;
        if(!(spec.flags&TW_REQUEST_BACKGROUND))return requests.submit(owner,spec,out,headers);
        auto auth=owners.authorize(owner,TW_PERM_BACKGROUND);
        if(auth!=TW_OK)return auth;
        auto& stamp=background_request_[owner.slot-1];
        if(same(stamp.owner,owner)&&(now<stamp.ms||now-stamp.ms<1000))return TW_BUSY;
        auto rc=requests.submit(owner,spec,out,headers);
        if(rc==TW_OK)stamp={owner,now};
        return rc;
    }
    tw_status subscribe(tw_owner owner,tw_event_kind kind,bool enabled) {
        if(enabled&&!foreground(owner))return TW_DENIED;
        return events.subscribe(owner,kind,enabled);
    }
    tw_status take_event(tw_owner owner, tw_event& out) {
        out = {};
        if(ui.detaching(owner))return TW_BUSY;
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
        memory.clear(owner);
        resources.release_owner(owner);
        return owners.retire(owner);
    }
    void tick(uint64_t now) { timers.tick(now, ui.foreground_available(), ui.foreground()); }
    uint64_t next_deadline() const { return timers.next_deadline(ui.foreground_available(), ui.foreground()); }
private:
    struct RequestStamp {tw_owner owner{};uint64_t ms=0;};
    std::array<RequestStamp,OwnerRegistry::capacity> background_request_{};
};
} // namespace twatch::sdk
