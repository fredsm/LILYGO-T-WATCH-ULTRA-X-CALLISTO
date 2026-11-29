#ifdef NDEBUG
#undef NDEBUG
#endif
#include "transport.h"
#include <cassert>
#include <thread>
#include <cstdio>
#include <cstring>
using namespace twatch::sdk;
struct FakeRenderer : Renderer {
    unsigned applied=0,clears=0; bool fail_clear=false;
    tw_ui_command last{};
    tw_status apply(const tw_ui_command& c)override{last=c;++applied;return TW_OK;}
    tw_status clear(tw_owner)override{++clears;return fail_clear?TW_BUSY:TW_OK;}
};
struct FakeIo : IoBackend {
    unsigned jobs=0;
    tw_request_result execute(const RequestJob&,const std::atomic<bool>& c)override{
        ++jobs;tw_request_result r{};r.status=c.load()?TW_CANCELLED:TW_OK;return r;
    }
};
static tw_handle make(Transport& t,tw_owner o,tw_widget_kind k,tw_handle parent={}){
    tw_widget_spec s{};s.kind=k;s.parent=parent;tw_handle h{};
    assert(t.runtime.ui.create(o,s,h)==TW_OK);return h;
}
int main(){
    Mailbox<unsigned,7> m;
    for(unsigned i=0;i<7;++i)assert(m.push(i));
    assert(!m.push(7));
    for(unsigned i=0;i<7;++i){unsigned v;assert(m.pop(v)&&v==i);}
    std::thread producer([&]{for(unsigned i=0;i<100000;++i)while(!m.push(i))std::this_thread::yield();});
    for(unsigned i=0;i<100000;++i){unsigned v;while(!m.pop(v))std::this_thread::yield();assert(v==i);}
    producer.join();
    Transport t;FakeRenderer r;FakeIo io;tw_owner o{};
    constexpr auto perms=TW_PERM_STORAGE_PRIVATE|TW_PERM_POWER_READ;
    assert(t.runtime.owners.activate("example.test","app",perms,perms,o)==TW_OK);
    assert(t.start({0,1},true)==TW_UNAVAILABLE);
    assert(t.start(o,true)==TW_UNAVAILABLE);
    t.ui_visibility(true);assert(t.start(o,true)==TW_OK&&!t.quiescent());
    auto screen=make(t,o,TW_WIDGET_SCREEN),button=make(t,o,TW_WIDGET_BUTTON,screen);
    assert(t.runtime.ui.show(o,screen)==TW_OK);
    t.dispatch(1);t.ui_visibility(false);t.ui_poll(r);
    t.dispatch(2);assert(r.applied==0);
    t.ui_visibility(true);
    for(unsigned i=0;i<5;++i){t.dispatch(3+i);t.ui_poll(r);}
    assert(r.applied==3&&r.last.op==TW_UI_SHOW);
    InputPacket p{};p.owner=o;p.widget=button;p.scene_epoch=r.last.scene_epoch;p.kind=TW_EVENT_CLICK;p.now=10;
    assert(t.post_input(p));
    t.ui_visibility(false);t.ui_visibility(true); // hide/show before dispatch: old tap discarded
    t.dispatch(10);tw_event e{};assert(t.runtime.take_event(o,e)==TW_NOT_FOUND);
    p.now=11;assert(t.post_input(p));t.dispatch(11);
    assert(t.runtime.take_event(o,e)==TW_OK&&e.kind==TW_EVENT_CLICK);
    for(unsigned i=0;i<8;++i)assert(t.post_input(p));
    assert(!t.post_input(p)&&t.dropped_input()==1);
    t.ui_visibility(false);t.dispatch(12);t.ui_visibility(true);t.dispatch(13);
    assert(t.runtime.take_event(o,e)==TW_NOT_FOUND);
    CachedSamples cache{};cache.power=true;cache.power_value={14,88,160,0,0,0,0};
    assert(t.publish(cache));assert(!t.publish(cache));t.dispatch(14);
    tw_power_snapshot power{};assert(t.runtime.snapshots.power(o,14,0,power)==TW_OK&&power.battery_percent==88);
    tw_request_spec spec{};spec.kind=TW_STORAGE_READ;spec.target_length=1;spec.target[0]='a';spec.read_limit=10;
    tw_handle req{};assert(t.runtime.requests.submit(o,spec,req)==TW_OK);
    t.dispatch(15);t.worker_poll(io);t.dispatch(16);
    assert(io.jobs==1&&t.runtime.take_event(o,e)==TW_OK&&e.kind==TW_EVENT_STORAGE);
    tw_request_result res{};assert(t.runtime.requests.take_result(o,req,res)==TW_OK&&res.status==TW_OK);
    assert(t.runtime.requests.submit(o,spec,req)==TW_OK);t.dispatch(17);
    for(unsigned i=0;i<Ui::queue_capacity;++i)assert(t.runtime.ui.set_text(o,button,{})==TW_OK);
    t.shutdown(true);assert(!t.callbacks_allowed());
    t.dispatch(18);assert(t.runtime.owners.authorize(o,0)==TW_CANCELLED);
    r.fail_clear=true;t.ui_poll(r);t.dispatch(19);
    assert(t.retire(o,true)==TW_BUSY&&!t.quiescent());
    r.fail_clear=false;t.ui_poll(r);t.dispatch(20);
    assert(t.retire(o,true)==TW_BUSY); // queued worker cancellation not yet ACKed
    t.worker_poll(io);t.dispatch(21);
    assert(io.jobs==1); // cancelled before backend called
    assert(t.retire(o,false)==TW_BUSY);
    assert(t.retire(o,true)==TW_OK&&t.quiescent()&&!t.foreground_active());
    assert(t.runtime.owners.authorize(o,0)==TW_STALE);
    assert(!t.post_input(p));assert(r.clears==2);
    std::printf("Transport: mailbox ordering, visibility epochs, saturation, cancellation and cleanup ACKs passed (%zu bytes)\n",sizeof(Transport));
}
