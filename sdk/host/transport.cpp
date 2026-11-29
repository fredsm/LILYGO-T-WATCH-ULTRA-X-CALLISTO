#include "transport.h"
namespace twatch::sdk {
tw_status Transport::start(tw_owner owner,bool foreground) {
    // Publish admission in progress before checking the irreversible shutdown gate.
    quiescent_.store(false,std::memory_order_seq_cst);
    auto fail=[this](tw_status rc){publish_state();return rc;};
    if(shutdown_requested() || !owner.slot || !owner.generation || owner.slot>active_.size()) return fail(TW_UNAVAILABLE);
    auto rc=runtime.owners.authorize(owner,0);
    if(rc!=TW_OK) return fail(rc);
    if(!empty(active_[owner.slot-1])) return fail(TW_BUSY);
    if(!foreground&&runtime.owners.authorize(owner,TW_PERM_BACKGROUND)!=TW_OK)return fail(TW_DENIED);
    if(foreground) {
        if(!visible_.load(std::memory_order_acquire)) return fail(TW_UNAVAILABLE);
        runtime.ui.available(true);
        rc=runtime.ui.attach(owner);
        if(rc!=TW_OK) return fail(rc);
        ui_blocked_.store(false,std::memory_order_release);
        exit_.store(false,std::memory_order_release);
        foreground_active_.store(true,std::memory_order_release);
    }
    if(!foreground){background_active_.store(true,std::memory_order_release);exit_.store(false,std::memory_order_release);}
    active_[owner.slot-1]=owner; publish_state(); return TW_OK;
}
tw_status Transport::stop(tw_owner owner) {
    if(!owner.slot || !owner.generation || owner.slot>active_.size() || !same(active_[owner.slot-1],owner)) return TW_STALE;
    if(same(runtime.ui.foreground(),owner)) ui_blocked_.store(true,std::memory_order_release);
    auto rc=runtime.begin_stop(owner);
    if(!empty(io_pending_.handle) && same(io_pending_.identity.owner,owner))
        cancel_.store(true,std::memory_order_release);
    publish_state(); return rc;
}
tw_status Transport::retire(tw_owner owner,bool engine_quiescent) {
    if(!owner.slot || !owner.generation || owner.slot>active_.size() || !same(active_[owner.slot-1],owner)) return TW_STALE;
    auto rc=runtime.finish_stop(owner,engine_quiescent);
    if(rc==TW_OK) {
        active_[owner.slot-1]={};
        if(empty(runtime.ui.foreground())) foreground_active_.store(false,std::memory_order_release);
        bool any=false;for(auto a:active_)if(!empty(a))any=true;
        if(!any){
            exit_.store(false,std::memory_order_release);
            background_active_.store(false,std::memory_order_release);
        }
        publish_state();
    }
    return rc;
}
void Transport::ui_visibility(bool available) {
    if(visible_.load(std::memory_order_relaxed)!=available) {
        visibility_epoch_.fetch_add(1,std::memory_order_release);
        visible_.store(available,std::memory_order_release);
    }
}
bool Transport::post_input(const InputPacket& input) {
    if(!foreground_active() || !visible_.load(std::memory_order_acquire) || ui_blocked_.load(std::memory_order_acquire) ||
       shutdown_requested() || host_exit_requested()) return false;
    auto copy=input; copy.visibility_epoch=visibility_epoch_.load(std::memory_order_acquire);
    if(inputs_.push(copy)) return true;
    dropped_.fetch_add(1,std::memory_order_relaxed); return false;
}
bool Transport::publish(const CachedSamples& samples) {return samples_.push(samples);}
void Transport::shutdown(bool requested) {
    if(requested) {
        shutdown_.store(true,std::memory_order_seq_cst);
        ui_blocked_.store(true,std::memory_order_release);
        cancel_.store(true,std::memory_order_release);
    }
}
void Transport::ui_poll(Renderer& renderer) {
    if(ui_ack_pending_) {
        if(!ui_acks_.push(ui_ack_)) return;
        ui_ack_pending_=false;
    }
    UiPacket packet{};
    if(!ui_commands_.pop(packet)) return;
    tw_status rc;
    if(packet.cleanup) rc=renderer.clear(packet.owner);
    else if(ui_blocked_.load(std::memory_order_acquire) || shutdown_requested() || host_exit_requested()) rc=TW_CANCELLED;
    else if(!visible_.load(std::memory_order_acquire)) rc=TW_UNAVAILABLE;
    else rc=renderer.apply(packet.command);
    ui_ack_={packet.sequence,rc}; ui_ack_pending_=!ui_acks_.push(ui_ack_);
}
void Transport::worker_poll(IoBackend& backend) {
    if(io_ack_pending_) {
        if(!results_.push(io_ack_)) return;
        io_ack_pending_=false;
    }
    RequestJob job{};
    if(!jobs_.pop(job)) return;
    tw_request_result result{};
    if(cancel_.load(std::memory_order_acquire) || shutdown_requested()) result.status=TW_CANCELLED;
    else result=backend.execute(job,cancel_);
    io_ack_={job.identity.owner,job.handle,result};
    io_ack_pending_=!results_.push(io_ack_);
}
void Transport::ui_service() {
    UiAck ack{};
    if(ui_acks_.pop(ack) && ui_sent_ && ack.sequence==ui_pending_.sequence) {
        ui_sent_=false;
        if(ui_pending_.cleanup) {
            const bool detached=runtime.ui.detaching(ui_pending_.owner)&&
                runtime.owners.authorize(ui_pending_.owner,TW_PERM_BACKGROUND)==TW_OK;
            if(ack.status==TW_OK && runtime.ui.finish_cleanup(ui_pending_.owner)==TW_OK) {
                if(detached)background_active_.store(true,std::memory_order_release);
                ui_pending_={};
                foreground_active_.store(false,std::memory_order_release);
                // Exit remains sticky until the last runtime owner retires.
            }
            // On failure retain cleanup packet and retry; do not retire.
        } else if(runtime.ui.detaching(ui_pending_.owner)){
            // Detach intentionally invalidated this ordinary UI command.
            ui_pending_={};
        } else if(ack.status==TW_UNAVAILABLE &&
                  runtime.owners.authorize(ui_pending_.owner,0)==TW_OK) {
            // Renderer deferred due to current UI gate; retry when visible.
        } else {
            const auto owner=ui_pending_.owner;
            const bool exit=ui_pending_.command.op==TW_UI_EXIT;
            ui_pending_={};
            if(ack.status!=TW_OK || exit) stop(owner);
        }
    }
    if(ui_sent_) return;
    if(ui_pending_.sequence && !ui_pending_.cleanup &&
       (runtime.owners.authorize(ui_pending_.owner,0)!=TW_OK||runtime.ui.detaching(ui_pending_.owner))) ui_pending_={};
    if(!ui_pending_.sequence) {
        tw_owner owner{};
        if(runtime.ui.take_cleanup(owner)) ui_pending_={++ui_seq_,true,owner,{}};
        else {
            tw_ui_command command{};
            if(runtime.ui.take(command)==TW_OK) ui_pending_={++ui_seq_,false,command.owner,command};
        }
        // sequence zero is reserved; no in-flight ACK can survive the previous sequence.
        if(!ui_pending_.sequence && !empty(ui_pending_.owner)) ui_pending_.sequence=++ui_seq_;
    }
    if(ui_pending_.sequence && (ui_pending_.cleanup || visible_.load(std::memory_order_acquire)))
        ui_sent_=ui_commands_.push(ui_pending_);
}
void Transport::io_service(uint64_t now) {
    IoAck ack{};
    if(results_.pop(ack) && io_sent_ && same(ack.owner,io_pending_.identity.owner) && same(ack.handle,io_pending_.handle)) {
        runtime.requests.complete(ack.owner,ack.handle,ack.result,now);
        io_pending_={}; io_sent_=false;
    }
    if(!empty(io_pending_.handle)) {
        if(runtime.requests.cancelled(io_pending_.identity.owner,io_pending_.handle) || shutdown_requested())
            cancel_.store(true,std::memory_order_release);
    } else if(!shutdown_requested() && runtime.next_job(now,io_pending_)==TW_OK) {
        cancel_.store(false,std::memory_order_release);
        if(shutdown_requested()) cancel_.store(true,std::memory_order_release);
    }
    if(!empty(io_pending_.handle) && !io_sent_) io_sent_=jobs_.push(io_pending_);
}
void Transport::publish_state() {
    bool active=false;
    for(auto owner:active_) if(!empty(owner)) {active=true;break;}
    quiescent_.store(!active && empty(io_pending_.handle) && !ui_pending_.sequence,std::memory_order_seq_cst);
    busy_.store(!empty(io_pending_.handle) || ui_sent_ || runtime.next_deadline()!=UINT64_MAX,
                std::memory_order_release);
}
void Transport::dispatch(uint64_t now) {
    const auto epoch=visibility_epoch_.load(std::memory_order_acquire);
    if(epoch!=seen_visibility_) {runtime.ui.available(false);seen_visibility_=epoch;}
    runtime.ui.available(visible_.load(std::memory_order_acquire) && !shutdown_requested());
    if(shutdown_requested()) for(auto owner:active_) if(!empty(owner)) stop(owner);
    if(host_exit_requested())for(auto owner:active_)if(!empty(owner))stop(owner);
    if(!empty(runtime.ui.foreground())&&(runtime.ui.detaching(runtime.ui.foreground())||
       runtime.owners.authorize(runtime.ui.foreground(),0)!=TW_OK))
        ui_blocked_.store(true,std::memory_order_release);
    if(back_.exchange(false,std::memory_order_acq_rel) && !shutdown_requested() && !host_exit_requested() &&
       !empty(runtime.ui.foreground())) {
        if(runtime.ui.back(runtime.ui.foreground())!=TW_OK) request_exit();
    }
    CachedSamples s{};
    if(samples_.pop(s)) {
        if(s.power && runtime.snapshots.publish(s.power_value)) runtime.events.publish(TW_EVENT_BATTERY,s.power_value.battery_percent,now);
        if(s.time && runtime.snapshots.publish(s.time_value)) runtime.events.publish(TW_EVENT_TIME,0,now);
        else if(!s.time) runtime.snapshots.invalidate_time();
        if(s.gps && runtime.snapshots.publish(s.gps_value)) runtime.events.publish(TW_EVENT_GPS,s.gps_value.valid_fix,now);
        if(s.sensors) runtime.snapshots.publish(s.sensor_value);else runtime.snapshots.invalidate_sensors();
        if(s.diagnostics) runtime.snapshots.publish(s.diagnostics_value);else runtime.snapshots.invalidate_diagnostics();
    }
    InputPacket input{};
    // bounded arrivals per turn; old owner/scene/locked input rejected.
    for(unsigned i=0;i<4 && inputs_.pop(input);++i)
        if(input.visibility_epoch==seen_visibility_ && !shutdown_requested() && !host_exit_requested())
            if(runtime.ui.input(input.owner,input.widget,input.scene_epoch,input.kind,input.text,input.value,input.now)==TW_BUSY)
                dropped_.fetch_add(1,std::memory_order_relaxed);
    if(!shutdown_requested()) runtime.tick(now);
    ui_service(); io_service(now); runtime.requests.notify(); publish_state();
}
} // namespace twatch::sdk
