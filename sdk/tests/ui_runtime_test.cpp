#ifdef NDEBUG
#undef NDEBUG
#endif
#include "runtime.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
using namespace twatch::sdk;
static tw_text text(const char* s) {
    tw_text t{}; t.length = uint16_t(std::strlen(s));
    assert(t.length <= TW_TEXT_MAX); std::memcpy(t.bytes, s, t.length); return t;
}
static tw_handle make(Runtime& rt, tw_owner o, tw_widget_kind k, tw_handle parent = {}, const char* s = "") {
    tw_widget_spec spec{}; spec.kind = k; spec.parent = parent; spec.text = text(s);
    if (k == TW_WIDGET_TEXT || k == TW_WIDGET_PASSWORD || k == TW_WIDGET_NUMBER) spec.input_limit = 12;
    tw_handle h{}; assert(rt.ui.create(o, spec, h) == TW_OK); return h;
}
static void drain(Runtime& rt) {
    tw_ui_command cmd{}; while (rt.ui.take(cmd) == TW_OK) {}
}
int main() {
    Runtime rt;
    tw_owner a{}, b{};
    assert(rt.owners.activate("example.test", "ui", TW_PERM_POWER_READ, TW_PERM_POWER_READ, a) == TW_OK);
    assert(rt.owners.activate("example.test", "bg", TW_PERM_BACKGROUND, TW_PERM_BACKGROUND, b) == TW_OK);
    assert(rt.ui.attach(a) == TW_UNAVAILABLE);
    rt.ui.available(true);
    assert(rt.ui.attach(a) == TW_OK);
    assert(rt.ui.attach(b) == TW_BUSY);
    auto screen = make(rt,a,TW_WIDGET_SCREEN,{},"Main");
    auto group = make(rt,a,TW_WIDGET_CONTAINER,screen);
    auto label = make(rt,a,TW_WIDGET_LABEL,group,"Hello");
    auto button = make(rt,a,TW_WIDGET_BUTTON,group,"Tap");
    auto field = make(rt,a,TW_WIDGET_NUMBER,group);
    auto password = make(rt,a,TW_WIDGET_PASSWORD,group);
    assert(rt.ui.set_text(b,label,text("bad")) == TW_DENIED);
    assert(rt.resources.check(b, label, ResourceKind::Widget) == TW_DENIED);
    assert(rt.resources.check(a, label, ResourceKind::Timer) == TW_INVALID);
    assert(rt.ui.destroy(a,group) == TW_BUSY);
    assert(rt.ui.show(a,screen) == TW_OK);
    tw_ui_command cmd{};
    assert(rt.ui.take(cmd) == TW_OK && cmd.op == TW_UI_CREATE && same(cmd.subject,screen));
    drain(rt);
    assert(rt.ui.set_text(a,label,text("updated")) == TW_OK);
    assert(rt.ui.take(cmd) == TW_OK && cmd.op == TW_UI_SET_TEXT && !std::strcmp(cmd.spec.text.bytes,"updated"));
    auto malformed = text("x");
    malformed.bytes[0] = char(0xC0);
    assert(rt.ui.set_text(a,label,malformed) == TW_INVALID);
    assert(rt.ui.set_text(a,label,text("你好")) == TW_OK);
    assert(rt.ui.set_text(a,password,text("1234")) == TW_INVALID);
    assert(rt.ui.input(a,button,rt.ui.scene_epoch(),TW_EVENT_CLICK,{},0,1) == TW_OK);
    assert(rt.ui.input(a,field,rt.ui.scene_epoch(),TW_EVENT_SUBMIT,text("abc"),0,2) == TW_INVALID);
    assert(rt.ui.input(a,field,rt.ui.scene_epoch(),TW_EVENT_SUBMIT,text("-42"),0,3) == TW_OK);
    assert(rt.ui.input(a,password,rt.ui.scene_epoch(),TW_EVENT_CHANGE,text("12"),0,3) == TW_INVALID);
    assert(rt.ui.input(a,password,rt.ui.scene_epoch(),TW_EVENT_SUBMIT,text("12"),0,4) == TW_OK);
    tw_event e{};
    assert(rt.events.take(a,e) == TW_OK && e.kind == TW_EVENT_CLICK);
    rt.ui.available(false);
    assert(rt.events.take(a,e) == TW_NOT_FOUND); // pending input cleared on lock
    assert(rt.ui.input(a,button,rt.ui.scene_epoch(),TW_EVENT_CLICK,{},0,5) == TW_UNAVAILABLE);
    assert(rt.ui.take(cmd) == TW_UNAVAILABLE);
    rt.ui.available(true);
    drain(rt);
    auto second = make(rt,a,TW_WIDGET_SCREEN,{},"Secondary");
    auto second_button = make(rt,a,TW_WIDGET_BUTTON,second,"2");
    const auto old_epoch = rt.ui.scene_epoch();
    assert(rt.ui.show(a,second) == TW_OK);
    assert(rt.ui.input(a,button,rt.ui.scene_epoch(),TW_EVENT_CLICK,{},0,6) == TW_DENIED);
    assert(rt.ui.input(a,second_button,rt.ui.scene_epoch(),TW_EVENT_CLICK,{},0,7) == TW_OK);
    assert(rt.ui.back(a) == TW_OK);
    assert(rt.ui.input(a,button,old_epoch,TW_EVENT_CLICK,{},0,8) == TW_STALE);
    assert(rt.events.take(a,e) == TW_NOT_FOUND); // no old second-screen tap
    assert(rt.ui.input(a,button,rt.ui.scene_epoch(),TW_EVENT_CLICK,{},0,8) == TW_OK);
    assert(rt.ui.destroy(a,button) == TW_OK);
    assert(rt.events.take(a,e) == TW_NOT_FOUND);
    assert(rt.ui.set_text(a,button,text("old")) == TW_STALE);
    auto replacement = make(rt,a,TW_WIDGET_BUTTON,group,"new");
    assert(button.slot == replacement.slot && button.generation != replacement.generation);
    drain(rt);
    // Queue-full updates and create are atomic/backpressured.
    for (unsigned i=0;i<Ui::queue_capacity;++i) assert(rt.ui.set_text(a,label,text("x")) == TW_OK);
    tw_widget_spec spec{}; spec.kind=TW_WIDGET_LABEL; spec.parent=group; tw_handle out{7,7};
    assert(rt.ui.create(a,spec,out) == TW_BUSY && empty(out));
    assert(rt.ui.destroy(a,label) == TW_BUSY);
    drain(rt);
    assert(rt.ui.set_text(a,label,text("still live")) == TW_OK);

    assert(rt.events.subscribe(a,TW_EVENT_BATTERY,true) == TW_OK);
    assert(rt.events.subscribe(b,TW_EVENT_BATTERY,true) == TW_DENIED);
    rt.events.publish(TW_EVENT_BATTERY,10,100);
    rt.events.publish(TW_EVENT_BATTERY,20,110);
    assert(rt.events.take(a,e) == TW_OK && e.value==20 && e.timestamp_ms==110);
    assert(rt.events.take(a,e) == TW_NOT_FOUND);
    tw_handle t{}, bg{}, one{};
    assert(rt.timers.start(a,{10,0,0},100,t)==TW_INVALID);
    assert(rt.timers.start(a,{50,100,0},100,t)==TW_INVALID);
    assert(rt.timers.start(a,{50,250,TW_TIMER_BACKGROUND},100,t)==TW_DENIED);
    assert(rt.timers.start(a,{50,250,0},100,t)==TW_OK);
    assert(rt.timers.start(b,{50,250,TW_TIMER_BACKGROUND},100,bg)==TW_OK);
    assert(rt.timers.start(a,{75,0,0},100,one)==TW_OK);
    assert(rt.next_deadline()==150);
    rt.tick(149); assert(rt.events.pending()==0);
    rt.tick(150);
    assert(rt.events.take(a,e)==TW_OK && same(e.subject,t));
    assert(rt.events.take(b,e)==TW_OK && same(e.subject,bg));
    rt.ui.available(false);
    rt.tick(1000);
    assert(rt.events.take(a,e)==TW_NOT_FOUND);
    assert(rt.events.take(b,e)==TW_OK);
    rt.ui.available(true); rt.tick(1001);
    assert(rt.events.take(a,e)==TW_OK);
    assert(rt.events.take(a,e)==TW_OK);
    assert(rt.events.take(a,e)==TW_NOT_FOUND);
    assert(rt.next_deadline()==1250);
    assert(rt.timers.cancel(a,one)==TW_STALE);
    assert(rt.timers.cancel(a,t)==TW_OK);
    assert(rt.timers.cancel(b,bg)==TW_OK);
    assert(rt.next_deadline()==std::numeric_limits<uint64_t>::max());
    // Full command queue cannot block teardown.
    drain(rt);
    for(unsigned i=0;i<Ui::queue_capacity;++i) assert(rt.ui.set_text(a,label,text("x"))==TW_OK);
    assert(rt.begin_stop(a)==TW_OK);
    assert(rt.ui.pending()==0);
    assert(rt.ui.attach(b)==TW_BUSY);
    assert(rt.finish_stop(a,true)==TW_BUSY);
    tw_owner clear{};
    assert(rt.ui.take_cleanup(clear) && same(clear,a));
    assert(!rt.ui.take_cleanup(clear));
    assert(rt.ui.finish_cleanup(b)==TW_INVALID);
    assert(rt.ui.finish_cleanup(a)==TW_OK);
    assert(rt.finish_stop(a,false)==TW_BUSY);
    assert(rt.finish_stop(a,true)==TW_OK);
    assert(rt.owners.authorize(a,0)==TW_STALE);
    assert(rt.ui.attach(b)==TW_OK);
    auto bg_screen = make(rt,b,TW_WIDGET_SCREEN);
    assert(rt.ui.show(b,bg_screen)==TW_OK);
    assert(rt.ui.back(b)==TW_OK);
    assert(rt.ui.set_text(b,bg_screen,text("closed"))==TW_CANCELLED);
    drain(rt); assert(rt.begin_stop(b)==TW_OK);
    assert(rt.ui.take_cleanup(clear) && same(clear,b));
    assert(rt.ui.finish_cleanup(b)==TW_OK && rt.finish_stop(b,true)==TW_OK);
    std::printf("UI, navigation, input, events, timers and cleanup: PASS; host model %zu bytes\n",sizeof(Runtime));
}
