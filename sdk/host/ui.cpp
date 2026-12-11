#include "ui.h"

namespace twatch::sdk {
namespace {
bool container(tw_widget_kind k) { return k == TW_WIDGET_SCREEN || k == TW_WIDGET_CONTAINER; }
bool edit(tw_widget_kind k) { return k == TW_WIDGET_TEXT || k == TW_WIDGET_NUMBER || k == TW_WIDGET_PASSWORD; }
bool numeric(const tw_text& t, bool final) {
    if (!t.length) return !final;
    unsigned i = t.bytes[0] == '-' ? 1 : 0;
    if (i == t.length) return !final;
    for (; i < t.length; ++i) if (t.bytes[i] < '0' || t.bytes[i] > '9') return false;
    return true;
}
bool valid_spec(const tw_widget_spec& s) {
    if (s.kind < TW_WIDGET_SCREEN || s.kind > TW_WIDGET_PASSWORD ||
        !valid_text(s.text, s.kind == TW_WIDGET_LABEL)) return false;
    if (s.kind == TW_WIDGET_CONTAINER && s.text.length) return false;
    if (edit(s.kind)) {
        if (!s.input_limit || s.input_limit > TW_TEXT_MAX || s.text.length > s.input_limit ||
            (s.kind == TW_WIDGET_PASSWORD && s.text.length)) return false;
        if (s.kind == TW_WIDGET_NUMBER && !numeric(s.text, false)) return false;
    } else if (s.input_limit) return false;
    if (s.kind == TW_WIDGET_SLIDER)
        return s.min_value < s.max_value && s.value >= s.min_value && s.value <= s.max_value;
    if (s.min_value || s.max_value) return false;
    return s.kind == TW_WIDGET_TOGGLE ? (s.value == 0 || s.value == 1) : s.value == 0;
}
}

tw_status Ui::gate(tw_owner owner) const {
    auto rc = owners_.authorize(owner, 0);
    if (rc != TW_OK) return rc;
    if (!same(owner, foreground_)) return TW_DENIED;
    if (cleaning_ || exiting_) return TW_CANCELLED;
    return visible_ ? TW_OK : TW_UNAVAILABLE;
}

tw_status Ui::attach(tw_owner owner) {
    auto rc = owners_.authorize(owner, 0);
    if (rc != TW_OK) return rc;
    if (!visible_) return TW_UNAVAILABLE;
    if (!empty(foreground_)) return TW_BUSY;
    foreground_ = owner;
    return TW_OK;
}
void Ui::available(bool visible) {
    visible_ = visible;
    if (!visible && !empty(foreground_)) events_.clear_input(foreground_);
}
tw_status Ui::widget(tw_owner owner, tw_handle h, const Widget*& out) const {
    out = nullptr;
    auto rc = resources_.check(owner, h, ResourceKind::Widget);
    if (rc != TW_OK) return rc;
    const auto& w = widgets_[h.slot - 1];
    if (!same(w.handle, h)) return TW_STALE;
    out = &w;
    return TW_OK;
}

tw_status Ui::queue(tw_owner owner, tw_ui_op op, tw_handle h, const tw_widget_spec& spec, uint32_t epoch) {
    if (count_ >= queue_capacity) return TW_BUSY;
    queue_[count_] = {owner, op, epoch, h, spec};
    queue_[count_++].spec.text = copy_text(spec.text);
    return TW_OK;
}

tw_status Ui::create(tw_owner owner, const tw_widget_spec& spec, tw_handle& out) {
    out = {};
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    if (!valid_spec(spec)) return TW_INVALID;
    if (spec.kind == TW_WIDGET_SCREEN) {
        if (!empty(spec.parent)) return TW_INVALID;
    } else {
        const Widget* parent;
        rc = widget(owner, spec.parent, parent);
        if (rc != TW_OK) return rc;
        if (!container(parent->kind)) return TW_INVALID;
    }
    if (widget_count_ >= widget_limit) return TW_LIMIT;
    if (count_ >= queue_capacity) return TW_BUSY;
    rc = resources_.allocate(owner, ResourceKind::Widget, out);
    if (rc != TW_OK) return rc;
    widgets_[out.slot - 1] = {out, spec.parent, spec.kind, spec.min_value, spec.max_value, spec.input_limit};
    ++widget_count_;
    return queue(owner, TW_UI_CREATE, out, spec);
}

tw_status Ui::set_text(tw_owner owner, tw_handle h, const tw_text& text) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    const Widget* w;
    rc = widget(owner, h, w);
    if (rc != TW_OK) return rc;
    if (!valid_text(text, w->kind == TW_WIDGET_LABEL) || w->kind == TW_WIDGET_CONTAINER ||
        w->kind == TW_WIDGET_PASSWORD || (edit(w->kind) && text.length > w->input_limit) ||
        (w->kind == TW_WIDGET_NUMBER && !numeric(text, false))) return TW_INVALID;
    tw_widget_spec s{}; s.text = copy_text(text);
    return queue(owner, TW_UI_SET_TEXT, h, s);
}

tw_status Ui::set_value(tw_owner owner, tw_handle h, int32_t value) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    const Widget* w;
    rc = widget(owner, h, w);
    if (rc != TW_OK) return rc;
    if (w->kind == TW_WIDGET_TOGGLE ? (value != 0 && value != 1) :
        (w->kind != TW_WIDGET_SLIDER || value < w->min || value > w->max)) return TW_INVALID;
    tw_widget_spec s{}; s.value = value;
    return queue(owner, TW_UI_SET_VALUE, h, s);
}
tw_status Ui::destroy(tw_owner owner, tw_handle h) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    const Widget* w;
    rc = widget(owner, h, w);
    if (rc != TW_OK) return rc;
    for (const auto& child : widgets_) if (!empty(child.handle) && same(child.parent, h)) return TW_BUSY;
    for (unsigned i = 0; i < depth_; ++i) if (same(history_[i], h)) return TW_BUSY;
    rc = queue(owner, TW_UI_DESTROY, h);
    if (rc != TW_OK) return rc;
    events_.clear_subject(owner, h);
    widgets_[h.slot - 1] = {};
    --widget_count_;
    return resources_.release(owner, h, ResourceKind::Widget);
}
tw_status Ui::show(tw_owner owner, tw_handle screen) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    const Widget* w;
    rc = widget(owner, screen, w);
    if (rc != TW_OK) return rc;
    if (w->kind != TW_WIDGET_SCREEN) return TW_INVALID;
    if (depth_ && same(history_[depth_ - 1], screen)) return TW_OK;
    for (unsigned i = 0; i < depth_; ++i) if (same(history_[i], screen)) return TW_BUSY;
    if (depth_ == nav_depth) return TW_LIMIT;
    if (scene_epoch_ == UINT32_MAX) return TW_LIMIT;
    rc = queue(owner, TW_UI_SHOW, screen, {}, scene_epoch_+1);
    if (rc != TW_OK) return rc;
    ++scene_epoch_;
    history_[depth_++] = screen;
    events_.clear_input(owner);
    return TW_OK;
}
tw_status Ui::open_maps(tw_owner owner,const tw_map_launch& m){
    auto rc=gate(owner);if(rc!=TW_OK)return rc;
    rc=owners_.authorize(owner,TW_PERM_MAPS_OPEN);if(rc!=TW_OK)return rc;
    if(!depth_||m.action>TW_MAP_NAVIGATE_OFFLINE||m.profile>3||m.avoid_highways>1||m.prefer_trails>1||m.latitude_e7<-900000000||m.latitude_e7>900000000||m.longitude_e7<-1800000000||m.longitude_e7>1800000000)return TW_INVALID;
    tw_widget_spec s{};s.min_value=m.latitude_e7;s.max_value=m.longitude_e7;
    s.value=int32_t(m.action|(m.profile<<8)|(m.avoid_highways<<16)|(m.prefer_trails<<17));
    return queue(owner,TW_UI_MAPS,history_[depth_-1],s,scene_epoch_);
}
tw_status Ui::back(tw_owner owner) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    if (scene_epoch_ == UINT32_MAX) return TW_LIMIT;
    rc = depth_ > 1 ? queue(owner, TW_UI_SHOW, history_[depth_ - 2], {}, scene_epoch_+1) :
                     queue(owner, TW_UI_EXIT, {}, {}, scene_epoch_+1);
    if (rc != TW_OK) return rc;
    ++scene_epoch_;
    if (depth_) history_[--depth_] = {};
    if (!depth_) exiting_ = true;
    events_.clear_input(owner);
    return TW_OK;
}
bool Ui::displayed(tw_handle h) const {
    if (!depth_) return false;
    // Parent relationships are immutable and acyclic: a child can only be
    // created against an already-live container, and parents cannot be
    // destroyed before their children.
    for (unsigned i = 0; i < widget_limit; ++i) {
        if (same(h, history_[depth_ - 1])) return true;
        if (!h.slot || h.slot > widgets_.size()) return false;
        const auto& w = widgets_[h.slot - 1];
        if (!same(w.handle, h) || empty(w.parent)) return false;
        h = w.parent;
    }
    return false;
}
tw_status Ui::input(tw_owner owner, tw_handle h, uint32_t epoch, tw_event_kind kind, const tw_text& text,
                    int32_t value, uint64_t now) {
    auto rc = gate(owner);
    if (rc != TW_OK) return rc;
    const Widget* w;
    rc = widget(owner, h, w);
    if (rc != TW_OK) return rc;
    if (!displayed(h)) return TW_DENIED;
    if (!epoch || epoch != scene_epoch_) return TW_STALE;
    if (!valid_text(text) || (edit(w->kind) && text.length > w->input_limit)) return TW_INVALID;
    bool ok = false;
    switch (w->kind) {
        case TW_WIDGET_BUTTON: ok = kind == TW_EVENT_CLICK && !text.length && !value; break;
        case TW_WIDGET_TOGGLE: ok = kind == TW_EVENT_CHANGE && !text.length && (value == 0 || value == 1); break;
        case TW_WIDGET_SLIDER: ok = kind == TW_EVENT_CHANGE && !text.length && value >= w->min && value <= w->max; break;
        case TW_WIDGET_TEXT: ok = (kind == TW_EVENT_CHANGE || kind == TW_EVENT_SUBMIT) && !value; break;
        case TW_WIDGET_NUMBER: ok = (kind == TW_EVENT_CHANGE || kind == TW_EVENT_SUBMIT) &&
                                     !value && numeric(text, kind == TW_EVENT_SUBMIT); break;
        case TW_WIDGET_PASSWORD: ok = kind == TW_EVENT_SUBMIT && !value; break;
        default: break;
    }
    if (!ok) return TW_INVALID;
    tw_event e{}; e.kind = kind; e.subject = h; e.timestamp_ms = now; e.value = value; e.text = copy_text(text);
    return events_.enqueue(owner, e, kind == TW_EVENT_CHANGE);
}
tw_status Ui::take(tw_ui_command& out) {
    out = {};
    if (!count_) return TW_NOT_FOUND;
    if (cleaning_ || owners_.authorize(foreground_, 0) != TW_OK) return TW_CANCELLED;
    if (!visible_) return TW_UNAVAILABLE;
    out = queue_[0];
    for (unsigned i = 1; i < count_; ++i) queue_[i - 1] = queue_[i];
    queue_[--count_] = {};
    return TW_OK;
}
void Ui::clear_commands() {
    for (unsigned i = 0; i < count_; ++i) queue_[i] = {};
    count_ = 0;
}
tw_status Ui::begin_cleanup(tw_owner owner) {
    if (!same(foreground_, owner) || empty(owner)) return TW_NOT_FOUND;
    if (owners_.authorize(owner, 0) != TW_CANCELLED) return TW_BUSY;
    if (cleaning_) return TW_OK;
    cleaning_ = true;
    clear_commands();
    events_.clear_input(owner);
    return TW_OK;
}
tw_status Ui::begin_background_cleanup(tw_owner owner,bool host) {
    auto rc=host?owners_.authorize(owner,0):gate(owner);
    if(host&&rc==TW_OK&&(!same(foreground_,owner)||exiting_))return TW_DENIED;
    if(host&&rc==TW_OK&&background_cleanup_)return TW_OK;
    if(host&&rc==TW_OK&&cleaning_)return TW_DENIED;
    if(rc!=TW_OK)return rc;
    rc=owners_.authorize(owner,TW_PERM_BACKGROUND);
    if(rc!=TW_OK)return rc;
    cleaning_=background_cleanup_=true;
    clear_commands();events_.clear_input(owner);
    return TW_OK;
}
bool Ui::take_cleanup(tw_owner& owner) {
    owner = {};
    if (!cleaning_ || cleanup_taken_) return false;
    owner = foreground_; cleanup_taken_ = true;
    return true;
}
tw_status Ui::finish_cleanup(tw_owner owner) {
    if (!same(foreground_, owner) || !cleaning_ || !cleanup_taken_) return TW_INVALID;
    auto rc=owners_.authorize(owner,0);
    if(rc!=TW_CANCELLED && !(rc==TW_OK&&background_cleanup_))return TW_STALE;
    if(rc==TW_OK)for(auto& w:widgets_)if(!empty(w.handle))
        resources_.release(owner,w.handle,ResourceKind::Widget);
    widgets_ = {}; history_ = {}; depth_ = widget_count_ = 0; scene_epoch_=0;
    cleaning_ = cleanup_taken_ = exiting_ = background_cleanup_ = false;
    foreground_ = {};
    return TW_OK;
}
bool Ui::cleanup_pending(tw_owner owner) const {
    return !empty(owner) && same(owner, foreground_);
}
} // namespace twatch::sdk
