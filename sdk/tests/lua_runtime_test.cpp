#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine.h"
#include "vm.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <map>
using namespace twatch::sdk;
namespace u=twatch::addons::ui;
namespace a=twatch::addons;
const char* doc=R"({"ui_version":1,"start":"main","screens":[{"id":"main","title":"Lua","widgets":[{"id":"result","type":"label","text":"Ready"},{"id":"tap","type":"button","text":"Tap"},{"id":"field","type":"password","input_limit":16}]}]})";
struct RendererMock:Renderer {
    std::map<uint32_t,tw_widget_spec> nodes;
    tw_handle scene{},tap{},field{},label{};
    uint32_t epoch=0;
    tw_status apply(const tw_ui_command& c)override{
        if(c.op==TW_UI_CREATE){
            nodes[c.subject.slot]=c.spec;
            if(c.spec.kind==TW_WIDGET_LABEL)label=c.subject;
            if(c.spec.kind==TW_WIDGET_BUTTON)tap=c.subject;
            if(c.spec.kind==TW_WIDGET_PASSWORD)field=c.subject;
        }else if(c.op==TW_UI_SHOW){scene=c.subject;epoch=c.scene_epoch;}
        else if(c.op==TW_UI_SET_TEXT)nodes[c.subject.slot].text=c.spec.text;
        return TW_OK;
    }
    tw_status clear(tw_owner)override{nodes.clear();return TW_OK;}
    const char* text(){return nodes.at(label.slot).text.bytes;}
};
struct Io:IoBackend {
    unsigned count=0;
    tw_request_result execute(const RequestJob& j,const std::atomic<bool>& cancel)override{
        ++count;assert(!cancel.load());
        if(j.spec.kind==TW_NETWORK_HTTPS){
            std::array<HttpHeader,TW_HTTP_HEADER_COUNT> headers{};size_t n=0;
            assert(http_headers_parse(j.headers,headers,n)&&n==2);
            bool literal=false,vault=false;
            for(size_t i=0;i<n;++i){
                auto& h=headers[i];
                if(!strcmp(h.name,"X-Test"))literal=h.source==TW_HTTP_HEADER_LITERAL&&!strcmp(h.value,"value");
                if(!strcmp(h.name,"CF-Access-Client-Secret"))vault=h.source==TW_HTTP_HEADER_VAULT&&!strcmp(h.value,"api-header-home-secret");
            }
            assert(literal&&vault&&!strcmp(j.spec.target,"https://example.test/test"));
            tw_request_result r{};r.status=TW_OK;r.detail=200;r.body.length=2;memcpy(r.body.bytes,"ok",2);return r;
        }
        assert(j.spec.kind==TW_STORAGE_READ&&!strcmp(j.spec.target,"test.txt"));
        tw_request_result r{};r.status=TW_OK;r.body.length=5;memcpy(r.body.bytes,"saved",5);return r;
    }
};
struct Test {
    explicit Test(NetworkPolicy policy=nullptr):transport(policy){}
    Transport transport;
    RendererMock renderer;
    Io io;
    u::Engine engine{transport};
    uint64_t now=0;
    void pump(unsigned n=100){for(unsigned i=0;i<n;++i){now+=20;engine.tick(now);transport.ui_poll(renderer);transport.worker_poll(io);}}
    void start(std::string script,tw_permissions permission=0,uint16_t heap=64,bool headless=false){
        u::Launch l;assert(u::parse(doc,l.document)==a::Result::Ok);
        l.package="net.example.lua";l.tool="main";l.requested=permission;l.granted=permission;l.script=std::move(script);l.heap_kib=heap;
        transport.ui_visibility(!headless);assert(engine.start(std::move(l),headless)==TW_OK);pump();
    }
    void event(tw_handle h,tw_event_kind kind,const char* text=""){
        InputPacket p{};p.owner=engine.owner();p.widget=h;p.scene_epoch=renderer.epoch;p.kind=kind;
        p.text.length=uint16_t(strlen(text));strcpy(p.text.bytes,text);assert(transport.post_input(p));pump(20);
    }
    void exit(){transport.request_exit();pump();assert(!engine.active()&&transport.quiescent()&&renderer.nodes.empty());}
};
int main(){
    Test t;
    t.start(R"(
assert(io==nil and os==nil and package==nil and debug==nil and coroutine==nil)
assert(load==nil and loadfile==nil and dofile==nil and pcall==nil and xpcall==nil)
local clicks=0
function on_start()
    local rc,v=watch.battery()
    assert(rc==watch.DENIED and v==nil)
    assert(watch.https("GET","https://example.test/test")==watch.DENIED)
    assert(watch.https("GET","https://example.test/test",nil,false,{["X-Test"]="ok"})==watch.DENIED)
    assert(watch.https("GET","https://example.test/test",nil,false,{["CF-Access-Client-Secret"]={vault="api-header-home-secret"}})==watch.DENIED)
    assert(watch.https("GET","https://example.test/test",nil,false,{Host="evil.test"})==watch.INVALID)
    assert(watch.https("GET","https://example.test/test",nil,false,{["X-Test"]="a\r\nb"})==watch.INVALID)
    assert(watch.encrypt_payload("0123456789abcdef","secret")==watch.DENIED)
    assert(watch.set_text("result","Lua ready")==0)
end
function on_event(kind,id,value,text,token,status)
    if kind=="click" and id=="tap" then
        clicks=clicks+1
        assert(watch.set_text("result",tostring(clicks))==0)
    elseif kind=="submit" then
        assert(text==nil)
    end
end
)");
    assert(t.engine.active()&&!strcmp(t.renderer.text(),"Lua ready"));
    t.event(t.renderer.tap,TW_EVENT_CLICK);assert(!strcmp(t.renderer.text(),"1"));
    t.event(t.renderer.tap,TW_EVENT_CLICK);assert(!strcmp(t.renderer.text(),"2"));
    t.event(t.renderer.field,TW_EVENT_SUBMIT,"private");assert(t.engine.active());
    t.transport.ui_visibility(false);t.pump();assert(!t.transport.post_input({}));t.transport.ui_visibility(true);t.pump();
    t.exit();
    // Approved request with both header sources reaches the mock worker.
    Test net([](const tw_identity& id,const Authority& a){return !strcmp(id.package_id,"net.example.lua")&&!strcmp(a.host,"example.test")&&a.port==443;});
    net.start(R"(
function on_start()
    local rc, token=watch.https("GET","https://example.test/test",nil,false,{
        ["X-Test"]="value",
        ["CF-Access-Client-Secret"]={vault="api-header-home-secret"}
    })
    assert(rc==0 and token)
    assert(watch.https("GET","https://other.test/test")==watch.DENIED)
end
function on_event(kind,id,value,text,token,status)
    if kind=="https" then
        assert(status==0 and text=="ok")
        watch.set_text("result","Headers passed")
    end
end
)",TW_PERM_NETWORK_HTTPS);
    assert(net.engine.active()&&net.io.count==1&&!strcmp(net.renderer.text(),"Headers passed"));net.exit();
    // Fresh VM, timers and asynchronous storage via the same SDK request broker.
    Test s;
    s.start(R"(
function on_start()
    assert(watch.storage_read("test.txt")==0)
    local rc,cipher=watch.encrypt_payload("0123456789abcdef","secret")
    assert(rc==0 and #cipher==62 and cipher~="secret")
    local dc,clear=watch.decrypt_payload("0123456789abcdef",cipher)
    assert(dc==0 and clear=="secret")
    assert(watch.decrypt_payload("1123456789abcdef",cipher)==watch.DENIED)
    local rc,tid=watch.timer(50)
    assert(rc==0 and tid)
end
function on_event(kind,id,value,text,token,status)
    if kind=="storage" then assert(status==0 and text=="saved"); saved=true end
    if kind=="timer" then timer=true end
    if saved and timer then assert(watch.set_text("result","storage + timer")==0) end
end
)",TW_PERM_STORAGE_PRIVATE);
    assert(s.engine.active()&&s.io.count==1&&!strcmp(s.renderer.text(),"storage + timer"));s.exit();
    // Screen-off delivery and explicit detach retain only flagged work.
    Test bg;
    bg.start(R"(
function on_start()
    assert(watch.timer(5000,5000,true)==0)
    assert(watch.timer(50,0,true)~=0)
end
function on_event(kind,id,value,text,token,status)
    if kind=="click" then
        assert(watch.background()==0)
    elseif kind=="timer" and not watch.foreground() then
        assert(watch.set_text("result","hidden")~=0)
        assert(watch.timer(50,0)==watch.DENIED)
        assert(watch.storage_read("test.txt")==watch.DENIED)
        assert(watch.storage_read("test.txt",true)==0)
        assert(watch.storage_read("test.txt",true)==watch.BUSY)
    elseif kind=="storage" then
        assert(status==0 and text=="saved")
        watch.exit()
    end
end
)",TW_PERM_BACKGROUND|TW_PERM_STORAGE_PRIVATE);
    bg.event(bg.renderer.tap,TW_EVENT_CLICK);
    assert(bg.engine.active()&&!bg.transport.foreground_active()&&bg.renderer.nodes.empty());
    bg.transport.ui_visibility(false);bg.pump(300);
    assert(!bg.engine.active()&&bg.transport.quiescent()&&bg.io.count==1);
    Test hidden;
    hidden.start(R"(
function on_start()
    assert(watch.timer(5000,0,true)==0)
    assert(watch.timer(4000,0)==0)
end
function on_event(kind,id,value,text,token,status)
    if kind=="timer" then
        assert(not watch.foreground())
        assert(watch.storage_read("test.txt",true)==0)
    elseif kind=="storage" then
        watch.exit()
    end
end
)",TW_PERM_BACKGROUND|TW_PERM_STORAGE_PRIVATE);
    hidden.transport.ui_visibility(false);hidden.pump(300);
    assert(!hidden.engine.active()&&hidden.transport.quiescent()&&hidden.io.count==1);
    Test boot;
    boot.start(R"(
function on_start() error("must not build a foreground tool") end
function on_background_start()
    assert(not watch.foreground())
    assert(watch.timer(5000,0,true)==0)
end
function on_event(kind)
    if kind=="timer" then
        assert(watch.set_text("result","hidden")~=0)
        watch.exit()
    end
end
)",TW_PERM_BACKGROUND,64,true);
    assert(boot.engine.active()&&boot.transport.background_active()&&boot.renderer.nodes.empty());
    boot.pump(300);assert(!boot.engine.active()&&boot.transport.quiescent());
    Test missing;
    missing.start("function on_start() end",TW_PERM_BACKGROUND,64,true);
    assert(!missing.engine.active()&&missing.engine.error());
    Test no;
    no.start(R"(
function on_start()
    assert(watch.timer(1000,0,true)==watch.DENIED)
    assert(watch.background()==watch.DENIED)
end
)");
    assert(no.engine.active());no.exit();
    // Each fault must stop, close and retire its VM, renderer and SDK owner.
    for(const char* bad:{"while true do end","function on_start() error('bad') end","local x={}; while true do x[#x+1]=x end","local x = ", "function on_start() local f; f=function() return 1+f() end; f() end"}){
        Test f;f.start(bad,0,32);assert(!f.engine.active()&&f.transport.quiescent()&&f.engine.error()&&f.renderer.nodes.empty());
    }
    Test f;f.start("function on_event() while true do end end");
    f.event(f.renderer.tap,TW_EVENT_CLICK);f.pump();assert(!f.engine.active()&&f.transport.quiescent()&&f.engine.error());
    // Lua text loader rejects precompiled bytecode, even as a signed source.
    Test b;b.start("\x1bLua");assert(!b.engine.active()&&b.engine.error());
    for(unsigned i=0;i<20;++i){Test r;r.start("function on_start() assert(watch.set_text('result','ready')==0) end");assert(r.engine.active());r.exit();}
    puts("Lua sandbox, SDK event/permission/async storage/timer and fault lifecycle passed");
}
