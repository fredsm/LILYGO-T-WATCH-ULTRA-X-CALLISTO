#include "../../src/network_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "manager_service.h"
#include "manager_screen.h"
#include "platform_hooks.h"
#include "json_session.h"
#include "tool_policy.h"
#include "power_manager.h"
#include "sim/clock.hpp"
#include "sim/screens.hpp"
#include "SD.h"
#include "../../sdk/tests/signed_package_fixture.h"
#include <cassert>
#include <cstring>
using namespace twatch::addons;
static lv_obj_t* find(lv_obj_t* o,const lv_obj_class_t* type,const char* label=nullptr){
    if(lv_obj_check_type(o,type)&&(!label||!strcmp(lv_label_get_text(o),label)))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* x=find(lv_obj_get_child(o,i),type,label))return x;
    return nullptr;
}
static void pump(unsigned n=80){for(unsigned i=0;i<n;++i){lv_tick_inc(20);addon_sdk_ui_tick();lv_timer_handler();}}
static void job(Request r){assert(manager_start(std::move(r)));pump(2);assert(manager_view().result==Result::Ok);}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    static uint16_t buf[410*32]{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf,nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();assert(network_access_set_enabled(true));
    SigningKey key;auto pub=key.pem();auto f=SD.open("/Settings/addons-publisher.pem",FILE_WRITE);
    assert(f.write(reinterpret_cast<const uint8_t*>(pub.data()),pub.size())==pub.size());f.close();
    job({Action::InspectKey});Request trust{Action::TrustKey};trust.value=manager_view().candidate;job(trust);
    const char* scene=R"({"ui_version":1,"start":"main","screens":[
      {"id":"main","title":"Hello Watch","widgets":[
        {"id":"result","type":"label","text":"Ready"},
        {"id":"tap","type":"button","text":"Tap","on_click":{"action":"set_text","target":"result","text":"Tapped"}},
        {"id":"field","type":"text","input_limit":32,"on_submit":{"action":"copy_text","target":"result"}},
        {"id":"next","type":"button","text":"Next","on_click":{"action":"navigate","target":"second"}}]},
      {"id":"second","title":"Second","widgets":[{"id":"back","type":"button","text":"Back","on_click":{"action":"back"}}]}]})";
    auto data=archive(key,manifest("1.0.0"),"",scene);
    Request install{Action::InstallDirect};install.value="https://example.test/json.twp";
    manager_fixture(install.value,data);job(install);
    const char* ref="addon:net.test.demo/main";
    assert(!addon_manager_launch(ref)); // unopened tool defaults disabled
    Request enable{Action::SetTool,"net.test.demo","main"};enable.enabled=true;job(enable);
    assert(addon_manager_launch(ref));pump();
    auto* active=lv_screen_active();assert(active!=home&&find(active,&lv_label_class,"Hello Watch"));
    auto* tap=find(active,&lv_label_class,"Tap");assert(tap);
    lv_obj_send_event(lv_obj_get_parent(tap),LV_EVENT_CLICKED,nullptr);pump();
    assert(find(active,&lv_label_class,"Tapped"));
    auto* field=find(active,&lv_textarea_class);assert(field);
    lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr);
    auto* kb=find(active,&lv_keyboard_class);assert(kb);
    lv_textarea_set_text(field,"Round watch");lv_obj_send_event(kb,LV_EVENT_READY,nullptr);pump();
    assert(find(active,&lv_label_class,"Round watch"));
    lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr);assert(addon_sdk_handle_back());pump();
    assert(lv_screen_active()==active&&lv_obj_has_flag(kb,LV_OBJ_FLAG_HIDDEN));
    auto* next=find(active,&lv_label_class,"Next");assert(next);
    lv_obj_send_event(lv_obj_get_parent(next),LV_EVENT_CLICKED,nullptr);pump();
    assert(find(lv_screen_active(),&lv_label_class,"Second"));
    assert(addon_sdk_handle_back());pump();assert(lv_screen_active()==active);
    screenoff();pump();screenon();pump();assert(lv_screen_active()==active);
    assert(!manager_start({Action::Remove,"net.test.demo"}));
    assert(addon_sdk_handle_back());pump();assert(lv_screen_active()==home&&!addon_sdk_sleep_blocked());
    // Reject malformed UI without rendering it, even though the signed package is authentic.
    auto bad=archive(key,manifest("1.1.0"),"","{}");manager_fixture(install.value,bad);job(install);
    assert(addon_manager_launch(ref));pump();
    assert(manager_view().result==Result::Invalid&&!addon_sdk_sleep_blocked());
    // Same authenticated manager route, but Lua owns the button's dynamic behavior.
    auto m=manifest("1.2.0");
    auto pos=m.find("\"runtime\":\"json\"");
    assert(pos!=std::string::npos);
    m.replace(pos,strlen("\"runtime\":\"json\""),"\"runtime\":\"lua\",\"entry\":\"scripts/main.lua\"");
    auto lua=archive(key,m,"scripts/main.lua",scene,R"(
        local clicks=0
        function on_start() assert(watch.set_text("result","Lua ready")==0) end
        function on_event(kind,id)
            if kind=="click" and id=="tap" then
                clicks=clicks+1
                assert(watch.set_text("result","Lua taps: "..clicks)==0)
            end
        end
    )");
    manager_fixture(install.value,lua);job(install);
    assert(!addon_manager_launch(ref)); // runtime changes revoke enablement
    job(enable);assert(addon_manager_launch(ref));pump(120);
    active=lv_screen_active();assert(find(active,&lv_label_class,"Lua ready"));
    tap=find(active,&lv_label_class,"Tap");assert(tap);
    lv_obj_send_event(lv_obj_get_parent(tap),LV_EVENT_CLICKED,nullptr);pump();
    assert(find(active,&lv_label_class,"Lua taps: 1"));
    screenoff();pump();screenon();pump();assert(lv_screen_active()==active);
    assert(addon_sdk_handle_back());pump();assert(lv_screen_active()==home&&!addon_sdk_sleep_blocked());
    assert(addon_manager_launch(ref));pump(120);
    assert(find(lv_screen_active(),&lv_label_class,"Lua ready")); // fresh VM
    assert(addon_sdk_handle_back());pump();
    auto runaway=archive(key,manifest("1.3.0").replace(pos,strlen("\"runtime\":\"json\""),"\"runtime\":\"lua\",\"entry\":\"scripts/main.lua\""),
        "scripts/main.lua",scene,"while true do end");
    manager_fixture(install.value,runaway);job(install);assert(addon_manager_launch(ref));pump(120);
    assert(!addon_sdk_sleep_blocked());
    // Real manager route and LVGL renderer: grant background, detach to
    // home, keep running through screen off, stop from manager or lock.
    m=manifest("1.4.0","\"background\"");
    pos=m.find("\"runtime\":\"json\"");
    assert(pos!=std::string::npos);
    m.replace(pos,strlen("\"runtime\":\"json\""),"\"runtime\":\"lua\",\"entry\":\"scripts/main.lua\"");
    auto service=archive(key,m,"scripts/main.lua",scene,R"(
        function on_background_start()
            assert(watch.timer(1000,1000,true)==0)
        end
        function on_start()
            assert(watch.timer(1000,1000,true)==0)
            assert(watch.background()==0)
        end
        function on_event(kind)
            if kind=="timer" then
                assert(not watch.foreground())
                assert(watch.set_text("result","hidden")~=0)
            end
        end
    )");
    manager_fixture(install.value,service);job(install);
    enable.grants=TW_PERM_BACKGROUND;job(enable);
    assert(addon_manager_launch(ref));pump(120);
    assert(lv_screen_active()==home&&json_background_running()&&addon_sdk_sleep_blocked());
    screenoff();pump(120);screenon();pump();
    assert(json_background_running()&&lv_screen_active()==home);
    assert(!manager_start({Action::Remove,"net.test.demo"}));
    addon_manager_screen_show(false);pump();
    auto* stop=find(lv_screen_active(),&lv_label_class,"Stop all background add-ons");assert(stop);
    lv_obj_send_event(lv_obj_get_parent(stop),LV_EVENT_CLICKED,nullptr);pump();
    assert(!json_background_running()&&!addon_sdk_sleep_blocked());
    assert(addon_manager_launch(ref));pump(120);
    assert(json_background_running());
    screenlock();pump(120);assert(json_background_running(ref));
    screenunlock();pump();assert(json_background_running(ref));
    assert(tool_policy_set(ref,false));pump();assert(!json_background_running()&&!addon_sdk_sleep_blocked());
    assert(!json_background_start(ref)&&!addon_manager_launch(ref));
    tool_policy_load();assert(!tool_policy_enabled(ref));
    assert(tool_policy_set(ref,true));

    // Headless start does not change active screen. Persist startup preference,
    // then simulate the boot scheduler and run two distinct tools concurrently.
    auto second_manifest=m;
    auto package_pos=second_manifest.find("net.test.demo");
    second_manifest.replace(package_pos,strlen("net.test.demo"),"net.test.other");
    auto second=archive(key,second_manifest,"scripts/main.lua",scene,R"(
        function on_background_start() assert(watch.timer(1000,1000,true)==0) end
    )");
    manager_fixture(install.value,second);job(install);
    Request en2{Action::SetTool,"net.test.other","main"};en2.enabled=true;en2.grants=TW_PERM_BACKGROUND;job(en2);
    Request auto1{Action::SetAutoStart,"net.test.demo","main"};auto1.enabled=true;job(auto1);
    Request auto2{Action::SetAutoStart,"net.test.other","main"};auto2.enabled=true;job(auto2);
    auto* before=lv_screen_active();
    screenlock();json_autostart_begin();pump(200);
    const char* other="addon:net.test.other/main";
    assert(json_background_running(ref)&&json_background_running(other)&&json_background_count()==2);
    assert(lv_screen_active()==before);
    screenunlock();
    json_background_stop(ref);pump();assert(!json_background_running(ref)&&json_background_running(other));
    addon_manager_screen_show(false);pump();
    auto* global=find(lv_screen_active(),&lv_label_class,"Stop all background add-ons");assert(global);
    lv_obj_send_event(lv_obj_get_parent(global),LV_EVENT_CLICKED,nullptr);pump();
    assert(!json_background_running()&&!addon_sdk_sleep_blocked());
    // Simulator feature switch is a real runtime boundary, not just a label.
    assert(addon_sdk_enabled());
    assert(json_background_start(ref));pump(120);
    assert(json_background_running(ref));
    addon_sdk_set_enabled(false);pump(120);
    assert(!addon_sdk_enabled()&&!json_sessions_active()&&!addon_sdk_sleep_blocked());
    assert(!json_background_start(ref)&&!addon_manager_launch(ref)&&!manager_start({Action::Load}));
    auto* disabled_screen=lv_screen_active();
    addon_manager_screen_show(false);
    assert(lv_screen_active()==disabled_screen);
    addon_sdk_set_enabled(true);pump();
    assert(addon_sdk_enabled());
    assert(json_background_start(ref));pump(120);assert(json_background_running(ref));
    json_background_stop();pump(120);assert(!json_sessions_active());
}
