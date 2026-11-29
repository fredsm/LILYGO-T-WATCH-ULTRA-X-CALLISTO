#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine.h"
#include <cassert>
#include <cstring>
#include <map>
#include <cstdio>
using namespace twatch::addons;
using namespace twatch::sdk;
namespace u=twatch::addons::ui;
const char* sample=R"({
 "ui_version":1,"start":"main","screens":[
  {"id":"main","title":"Demo","widgets":[
   {"id":"box","type":"container"},
   {"id":"result","type":"label","parent":"box","text":"Ready"},
   {"id":"tap","type":"button","text":"Tap","on_click":{"action":"set_text","target":"result","text":"Clicked"}},
   {"id":"slider","type":"slider","min":-10,"max":10,"value":0,"on_change":{"action":"show_value","target":"result"}},
   {"id":"toggle","type":"toggle","value":0,"on_change":{"action":"show_value","target":"result"}},
   {"id":"name","type":"text","input_limit":24,"on_submit":{"action":"copy_text","target":"result"}},
   {"id":"number","type":"number","text":"-1","on_submit":{"action":"copy_text","target":"result"}},
   {"id":"password","type":"password","input_limit":8},
   {"id":"next","type":"button","text":"Next","on_click":{"action":"navigate","target":"other"}},
   {"id":"battery","type":"button","text":"Battery","on_click":{"action":"read_battery","target":"result"}}
  ]},
  {"id":"other","title":"Other","widgets":[{"id":"return","type":"button","text":"Back","on_click":{"action":"back"}}]}
 ]})";
struct Mock:Renderer{
    std::map<uint32_t,tw_widget_spec> widgets;
    std::map<std::string,tw_handle> labels;
    tw_owner owner{};tw_handle scene{};uint32_t epoch=0;
    bool error=false;
    tw_status apply(const tw_ui_command& c)override{
        if(error)return TW_IO_ERROR;
        owner=c.owner;
        if(c.op==TW_UI_CREATE){
            widgets[c.subject.slot]=c.spec;
            labels[c.spec.text.bytes]=c.subject;
        }else if(c.op==TW_UI_SHOW){scene=c.subject;epoch=c.scene_epoch;}
        else if(c.op==TW_UI_SET_TEXT)widgets[c.subject.slot].text=c.spec.text;
        else if(c.op==TW_UI_SET_VALUE)widgets[c.subject.slot].value=c.spec.value;
        else if(c.op==TW_UI_EXIT)scene={};
        return TW_OK;
    }
    tw_status clear(tw_owner)override{widgets.clear();scene={};return TW_OK;}
};
static void pump(u::Engine& e,Transport& t,Mock& r,unsigned n=64){for(unsigned i=0;i<n;++i){e.tick(i*20);t.ui_poll(r);}}
int main(){
    u::Document doc;assert(u::parse(sample,doc)==Result::Ok&&doc.nodes.size()==13);
    // Strict grammar and action targets, no script expressions, arbitrary fields or credentials copied.
    auto bad=[&](const char* s){u::Document d;assert(u::parse(s,d)!=Result::Ok);};
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"label","text":"x","text":"y"}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"slider","min":5,"max":1,"value":2}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"button","on_click":{"action":"network","target":"x"}}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"p","type":"password","on_submit":{"action":"copy_text","target":"l"}},{"id":"l","type":"label"}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"label","parent":"a"}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"label","text":"\u0000"}]}]})");
    bad(R"({"ui_version":1,"start":"x","screens":[{"id":"x","title":"X","widgets":[{"id":"a","type":"label","text":"\ud800"}]}]})");
    std::string large(u::max_document+1,' ');assert(u::parse(large,doc)==Result::Limit&&doc.nodes.size()==13);
    Transport t;t.ui_visibility(true);Mock r;u::Engine e(t);
    u::Launch launch{std::move(doc),"net.example.ui","main",0,0};
    assert(e.start(std::move(launch))==TW_OK);pump(e,t,r);assert(e.active()&&r.widgets.size()==13);
    auto h=r.labels.at("Ready");auto main=r.scene;
    auto event=[&](tw_handle handle,tw_event_kind kind,int value=0,const char* text=""){
        InputPacket p{};p.owner=e.owner();p.widget=handle;p.scene_epoch=r.epoch;p.kind=kind;p.value=value;
        p.text.length=uint16_t(strlen(text));strcpy(p.text.bytes,text);assert(t.post_input(p));pump(e,t,r,8);
    };
    event(r.labels.at("Battery"),TW_EVENT_CLICK);assert(!strcmp(r.widgets[h.slot].text.bytes,"Permission denied"));
    event(r.labels.at("Tap"),TW_EVENT_CLICK);assert(!strcmp(r.widgets[h.slot].text.bytes,"Clicked"));
    // slot IDs deterministic (screen, container, result, tap, slider, toggle, name, number, password...).
    event({5,1},TW_EVENT_CHANGE,-4);assert(!strcmp(r.widgets[h.slot].text.bytes,"-4"));
    event({7,1},TW_EVENT_SUBMIT,0,"Watch");assert(!strcmp(r.widgets[h.slot].text.bytes,"Watch"));
    event(r.labels.at("Next"),TW_EVENT_CLICK);assert(!same(r.scene,main));
    // Stale input from non-displayed page cannot change label.
    event(r.labels.at("Tap"),TW_EVENT_CLICK);assert(!strcmp(r.widgets[h.slot].text.bytes,"Watch"));
    event(r.labels.at("Back"),TW_EVENT_CLICK);assert(same(r.scene,main));
    t.ui_visibility(false);pump(e,t,r,4);assert(!t.post_input({}));
    t.ui_visibility(true);pump(e,t,r,4);
    t.request_back();pump(e,t,r,16);assert(!e.active()&&t.quiescent()&&r.widgets.empty());
    // Renderer failure and shutdown must retire the scene and owner.
    assert(u::parse(sample,doc)==Result::Ok);r.error=true;
    assert(e.start({std::move(doc),"net.example.ui","main",0,0})==TW_OK);pump(e,t,r);
    assert(!e.active()&&t.quiescent());
    r.error=false;assert(u::parse(sample,doc)==Result::Ok);
    assert(e.start({std::move(doc),"net.example.ui","main",TW_PERM_POWER_READ,TW_PERM_POWER_READ})==TW_OK);pump(e,t,r);
    h=r.labels.at("Ready");
    tw_power_snapshot power{};power.sample_ms=0;power.battery_percent=75;power.cpu_mhz=80;
    assert(t.runtime.snapshots.publish(power));
    event(r.labels.at("Battery"),TW_EVENT_CLICK);assert(!strcmp(r.widgets[h.slot].text.bytes,"75%"));
    t.shutdown(true);pump(e,t,r,32);assert(!e.active()&&t.quiescent());
    puts("JSON UI strict parser, SDK actions, navigation, input gates and cleanup passed");
}
