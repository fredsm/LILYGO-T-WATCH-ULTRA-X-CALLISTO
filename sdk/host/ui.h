#pragma once
#include "events.h"
#include <twatch/services.h>
#include <array>

namespace twatch::sdk {
// Single-dispatcher prototype. Renderer cannot call into extension code.
// Commands are copied into a bounded queue; actual LVGL application belongs
// to the UI task. An adapter failure requires stopping/clearing the owner.
class Ui {
public:
    static constexpr unsigned queue_capacity = 24;
    static constexpr unsigned widget_limit = 48;
    static constexpr unsigned nav_depth = 8;
    Ui(const OwnerRegistry& owners, Resources& resources, Events& events)
        : owners_(owners), resources_(resources), events_(events) {}
    // Host-only foreground lifecycle and power/lock gate.
    tw_status attach(tw_owner);
    void available(bool visible);
    uint32_t scene_epoch() const { return scene_epoch_; }
    tw_owner foreground() const { return foreground_; }
    bool foreground_available() const { return visible_ && !exiting_ && !cleaning_ && !empty(foreground_); }
    tw_status create(tw_owner, const tw_widget_spec&, tw_handle&);
    tw_status set_text(tw_owner, tw_handle, const tw_text&);
    tw_status set_value(tw_owner, tw_handle, int32_t);
    tw_status destroy(tw_owner, tw_handle);
    tw_status show(tw_owner, tw_handle);
    tw_status back(tw_owner);
    tw_status open_maps(tw_owner,const tw_map_launch&);
    // Host-originated widget event, validated and copied, no raw key codes.
    tw_status input(tw_owner, tw_handle, uint32_t scene_epoch, tw_event_kind, const tw_text&, int32_t, uint64_t);
    // UI adapter takes ordinary commands only when display/input is available.
    tw_status take(tw_ui_command&);
    // Separate guaranteed teardown handshake, not blocked by a full queue.
    tw_status begin_cleanup(tw_owner);
    tw_status begin_background_cleanup(tw_owner,bool host=false);
    bool detaching(tw_owner owner) const { return cleanup_pending(owner) && background_cleanup_; }
    bool take_cleanup(tw_owner&);
    tw_status finish_cleanup(tw_owner);
    bool cleanup_pending(tw_owner) const;
    unsigned pending() const { return count_; }
private:
    struct Widget { tw_handle handle{}, parent{}; tw_widget_kind kind=0;
                    int32_t min=0, max=0; uint16_t input_limit=0; };
    const OwnerRegistry& owners_;
    Resources& resources_;
    Events& events_;
    std::array<Widget, Resources::capacity> widgets_{};
    std::array<tw_ui_command, queue_capacity> queue_{};
    std::array<tw_handle, nav_depth> history_{};
    tw_owner foreground_{};
    unsigned count_=0, depth_=0, widget_count_=0;
    uint32_t scene_epoch_=0;
    bool visible_=false, exiting_=false, cleaning_=false, cleanup_taken_=false, background_cleanup_=false;
    tw_status gate(tw_owner) const;
    tw_status widget(tw_owner, tw_handle, const Widget*&) const;
    bool displayed(tw_handle) const;
    tw_status queue(tw_owner, tw_ui_op, tw_handle, const tw_widget_spec& = {}, uint32_t scene_epoch=0);
    void clear_commands();
};
} // namespace twatch::sdk
