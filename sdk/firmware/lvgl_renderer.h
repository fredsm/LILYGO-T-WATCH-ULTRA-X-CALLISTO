#pragma once
#include "transport.h"
#include <lvgl.h>
namespace twatch::sdk {
// UI owner only. No objects or event callbacks cross the SDK boundary.
class LvglRenderer final : public Renderer {
public:
    using Home = void (*)();
    LvglRenderer(Transport& transport,Home home):transport_(transport),home_(home){}
    tw_status apply(const tw_ui_command&) override;
    tw_status clear(tw_owner) override;
    bool scene_active() const;
    bool maps_handoff() const {return maps_handoff_;}
    bool return_from_maps();
    bool has_scene() const {return active_!=nullptr;}
    bool dismiss_keyboard(); // hardware back closes editing before navigation
    void conceal(); // lock/off: hide keyboard and discard password fields
    void set_now(uint64_t now) {now_=now;}
private:
    struct Entry {
        LvglRenderer* host=nullptr;
        tw_owner owner{}; tw_handle handle{};
        tw_widget_kind kind=0;
        lv_obj_t *obj=nullptr,*control=nullptr,*label=nullptr,*keyboard=nullptr,*root=nullptr;
        uint16_t limit=0;
    };
    std::array<Entry,Resources::capacity> entries_{};
    Transport& transport_; Home home_;
    lv_obj_t* active_=nullptr;
    uint32_t epoch_=0;
    uint64_t now_=0;
    bool applying_=false,maps_handoff_=false;
    Entry* find(tw_owner,tw_handle);
    Entry* root(lv_obj_t*);
    tw_status create(const tw_ui_command&);
    void emit(Entry&,tw_event_kind,int32_t=0);
    static void control_event(lv_event_t*);
    static void keyboard_event(lv_event_t*);
};
}
