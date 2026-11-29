#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <dlfcn.h>
using namespace twatch::sdk;
using namespace twatch::addons::native;
namespace {
uint64_t ticks=0;
uint64_t now(){return ticks;}
struct Fixture:Backend {
    void* lib=nullptr;int(*entry)(int,char**)=nullptr;unsigned unloads=0;
    bool load(const char* path){lib=dlopen(path,RTLD_NOW|RTLD_LOCAL);if(!lib)return false;entry=reinterpret_cast<int(*)(int,char**)>(dlsym(lib,"twatch_fixture_entry"));return entry;}
    tw_status call(tw_native_frame& f)override{
        char name[]="fixture";char* argv[]={name,reinterpret_cast<char*>(&f),nullptr};
        return entry&&entry(2,argv)==0?TW_OK:TW_IO_ERROR;
    }
    void unload()override{if(lib){dlclose(lib);lib=nullptr;entry=nullptr;++unloads;}}
};
struct Render:Renderer{
    tw_handle button{},label{};uint32_t epoch=0;bool changed=false,clear_allowed=true,cleared=false;
    tw_status apply(const tw_ui_command& c)override{
        if(c.op==TW_UI_CREATE&&c.spec.kind==TW_WIDGET_BUTTON)button=c.subject;
        if(c.op==TW_UI_CREATE&&c.spec.kind==TW_WIDGET_LABEL)label=c.subject;
        if(c.op==TW_UI_SHOW)epoch=c.scene_epoch;
        if(c.op==TW_UI_SET_TEXT&&same(c.subject,label)&&!strcmp(c.spec.text.bytes,"Count: 1"))changed=true;
        return TW_OK;
    }
    tw_status clear(tw_owner)override{if(!clear_allowed)return TW_BUSY;cleared=true;return TW_OK;}
};
void pump(Engine& e,Transport& t,Renderer& r,unsigned n=32){for(unsigned i=0;i<n;++i){++ticks;e.tick(now());t.ui_poll(r);}}
struct Background:Backend {
    unsigned events=0,stops=0,unloads=0;
    tw_handle timer{};
    tw_status call(tw_native_frame& f)override{
        if(f.operation==TW_NATIVE_START){
            tw_timer_spec s{1000,1000,TW_TIMER_BACKGROUND};
            assert(f.api->timer_start(f.owner,&s,&timer)==TW_OK);
            assert(f.api->background_detach(f.owner)==TW_OK);
        }else if(f.operation==TW_NATIVE_EVENT){
            assert(f.event.kind==TW_EVENT_TIMER&&(f.event.flags&TW_EVENT_BACKGROUND));
            tw_widget_spec s{};s.kind=TW_WIDGET_SCREEN;tw_handle h{};
            assert(f.api->ui_create(f.owner,&s,&h)==TW_DENIED);
            assert(f.api->session_stop(f.owner)==TW_OK);
            ++events;
        }else{assert(!f.api);++stops;}
        f.result=TW_OK;return TW_OK;
    }
    void unload()override{++unloads;}
};
struct Fault:Backend {
    unsigned calls=0,unloads=0;bool late=false;bool unset=false;
    tw_status call(tw_native_frame& f)override{
        ++calls;
        if(f.operation==TW_NATIVE_STOP){assert(!f.api);f.result=TW_OK;return TW_OK;}
        if(late)ticks+=50;
        if(!unset)f.result=TW_IO_ERROR;
        return TW_OK;
    }
    void unload()override{++unloads;}
};
}
int main(int argc,char** argv){
    assert(argc==2);
    Transport t;Fixture f;Engine e(t,f,now);t.ui_visibility(true);
    for(unsigned i=0;i<100;++i){
        assert(f.load(argv[1]));Render r;
        assert(e.start("net.example.probe","main",0,0)==TW_OK);pump(e,t,r);
        assert(e.active()&&r.epoch&&!empty(r.button));auto owner=e.owner();
        InputPacket p{};p.owner=owner;p.widget=r.button;p.scene_epoch=r.epoch;p.kind=TW_EVENT_CLICK;
        t.ui_visibility(false);pump(e,t,r);assert(!t.post_input(p));
        t.ui_visibility(true);pump(e,t,r);assert(t.post_input(p));pump(e,t,r);assert(r.changed);
        r.clear_allowed=false;t.request_exit();pump(e,t,r);assert(e.active()&&f.lib&&f.unloads==i);
        r.clear_allowed=true;pump(e,t,r);assert(!e.active()&&t.quiescent()&&f.unloads==i+1&&r.cleared);
        assert(t.runtime.owners.authorize(owner,0)==TW_STALE);
    }
    // Return without status, backend failure, and elapsed callback violations
    // must stop and retain the image until renderer/owner ACKs.
    for(unsigned i=0;i<3;++i){
        Transport tf;Fault backend;backend.unset=i==1;backend.late=i==2;Engine ef(tf,backend,now);Render r;
        tf.ui_visibility(true);assert(ef.start("net.example.probe","main",0,0)==TW_OK);pump(ef,tf,r);
        assert(!ef.active()&&tf.quiescent()&&backend.unloads==1&&backend.calls==2);
        assert(ef.status()==(i==0?TW_IO_ERROR:i==1?TW_INVALID:TW_LIMIT));
    }
    Transport tf;Background backend;Engine ef(tf,backend,now);Render r;tf.ui_visibility(true);
    assert(ef.start("net.example.probe","main",TW_PERM_BACKGROUND,TW_PERM_BACKGROUND)==TW_OK);
    pump(ef,tf,r);assert(ef.active()&&!tf.foreground_active()&&r.cleared);
    tf.ui_visibility(false);ticks+=1000;pump(ef,tf,r);
    assert(!ef.active()&&tf.quiescent()&&backend.events==1&&backend.stops==1&&backend.unloads==1);
    puts("Native host fixture SDK UI/event, visibility, fault, retained cleanup and 100 unload cycles passed");
}
