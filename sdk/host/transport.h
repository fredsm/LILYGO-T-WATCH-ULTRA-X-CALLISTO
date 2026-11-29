#pragma once
#include "runtime.h"
#include <atomic>
#include <array>

namespace twatch::sdk {
// SPSC bounded value mailbox: exactly one producer and one consumer.
// No blocking or allocation, no borrowed pointers. Capacity is N values.
template<class T, unsigned N> class Mailbox {
    static_assert(N>0, "nonempty mailbox");
public:
    bool push(const T& value) {
        auto head=head_.load(std::memory_order_relaxed);
        auto next=(head+1)%(N+1);
        if(next==tail_.load(std::memory_order_acquire)) return false;
        slots_[head]=value;
        head_.store(next,std::memory_order_release); return true;
    }
    bool pop(T& value) {
        auto tail=tail_.load(std::memory_order_relaxed);
        if(tail==head_.load(std::memory_order_acquire)) return false;
        value=slots_[tail]; slots_[tail]={};
        tail_.store((tail+1)%(N+1),std::memory_order_release); return true;
    }
private:
    std::array<T,N+1> slots_{};
    std::atomic<unsigned> head_{0},tail_{0};
};

struct InputPacket {
    tw_owner owner{}; tw_handle widget{}; uint32_t scene_epoch=0, visibility_epoch=0;
    tw_event_kind kind=0; tw_text text{}; int32_t value=0; uint64_t now=0;
};
struct CachedSamples {
    bool power=false,time=false,gps=false,sensors=false,diagnostics=false;
    tw_power_snapshot power_value{};
    tw_time_snapshot time_value{};
    tw_gps_snapshot gps_value{};
    tw_sensor_snapshot sensor_value{};
    tw_diagnostics_snapshot diagnostics_value{};
};

// Renderer only called by UI task. Clear must be idempotent; failures keep
// the owner alive and are retried, never acknowledged as successful.
class Renderer {
public:
    virtual ~Renderer()=default;
    virtual tw_status apply(const tw_ui_command&)=0;
    virtual tw_status clear(tw_owner)=0;
};
// Managed worker only. Backend must observe cancel and return an ACK even
// when cancelled. No SDK/LVGL callback can be invoked by the backend.
class IoBackend {
public:
    virtual ~IoBackend()=default;
    virtual tw_request_result execute(const RequestJob&,const std::atomic<bool>& cancel)=0;
};

class Transport {
public:
    explicit Transport(NetworkPolicy policy=nullptr):runtime(policy){}
    Transport(const Transport&)=delete;
    Transport& operator=(const Transport&)=delete;
    Runtime runtime; // dispatcher only, including ApiDispatch calls

    // Dispatcher-side lifecycle. Runtime activation must be tracked here.
    tw_status start(tw_owner owner,bool foreground);
    tw_status stop(tw_owner owner);
    tw_status retire(tw_owner owner,bool engine_quiescent);
    void dispatch(uint64_t now);

    // UI-owned mailbox endpoints. Call from existing UI owner only.
    void ui_visibility(bool available);
    bool post_input(const InputPacket&);
    bool publish(const CachedSamples&);
    void ui_poll(Renderer&);
    bool background_active() const {return background_active_.load(std::memory_order_acquire);}
    bool foreground_active() const {return foreground_active_.load(std::memory_order_acquire);}
    bool host_exit_requested() const {return exit_.load(std::memory_order_acquire);}
    void request_back() {back_.store(true,std::memory_order_release);}
    void request_exit() {exit_.store(true,std::memory_order_release);}
    // Authoritative power gate: no new callbacks/jobs once shutdown starts.
    void shutdown(bool requested); // sticky: false cannot reopen a shutdown instance
    bool shutdown_requested() const {return shutdown_.load(std::memory_order_seq_cst);}
    bool quiescent() const {return quiescent_.load(std::memory_order_seq_cst);}
    bool activity_pending() const {return busy_.load(std::memory_order_acquire);}
    bool callbacks_allowed() const {return !shutdown_requested() && !host_exit_requested();}
    // Dedicated worker context; may block in backend, never called from UI.
    void worker_poll(IoBackend&);
    // Dispatcher/UI owner only: wake the dedicated worker for a copied request.
    bool io_work_pending() const{return io_sent_;}
    uint32_t dropped_input() const {return dropped_.load(std::memory_order_relaxed);}
private:
    struct UiPacket { uint32_t sequence=0; bool cleanup=false; tw_owner owner{}; tw_ui_command command{}; };
    struct UiAck { uint32_t sequence=0; tw_status status=TW_INVALID; };
    struct IoAck { tw_owner owner{}; tw_handle handle{}; tw_request_result result{}; };
    Mailbox<UiPacket,1> ui_commands_;
    Mailbox<UiAck,1> ui_acks_;
    Mailbox<InputPacket,8> inputs_;
    Mailbox<CachedSamples,1> samples_;
    Mailbox<RequestJob,1> jobs_;
    Mailbox<IoAck,1> results_;
    std::array<tw_owner,OwnerRegistry::capacity> active_{};
    std::atomic<bool> visible_{false},shutdown_{false},exit_{false},ui_blocked_{false},
        back_{false},foreground_active_{false},background_active_{false},quiescent_{true},busy_{false},cancel_{false};
    std::atomic<uint32_t> dropped_{0},visibility_epoch_{0};
    uint32_t seen_visibility_=0;
    // Dispatcher-owned in-flight messages, retained until peer ACK.
    UiPacket ui_pending_{}; bool ui_sent_=false;
    uint32_t ui_seq_=0;
    RequestJob io_pending_{}; bool io_sent_=false;
    // UI and worker-owned outboxes in case completion slot unavailable.
    UiAck ui_ack_{}; bool ui_ack_pending_=false;
    IoAck io_ack_{}; bool io_ack_pending_=false;
    void ui_service();
    void io_service(uint64_t now);
    void publish_state();
};
} // namespace twatch::sdk
