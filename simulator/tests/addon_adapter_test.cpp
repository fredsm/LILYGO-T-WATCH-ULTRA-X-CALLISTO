#ifdef NDEBUG
#undef NDEBUG
#endif
#include "lvgl_renderer.h"
#include "platform_hooks.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "sim/clock.hpp"
#include "sim/screens.hpp"
#include <cassert>
#include <cstring>
using namespace twatch::sdk;
static tw_handle make(Transport& t,tw_owner o,tw_widget_kind k,tw_handle parent={},const char* text=""){
    tw_widget_spec s{};s.kind=k;s.parent=parent;s.text.length=uint16_t(strlen(text));strcpy(s.text.bytes,text);
    if(k>=TW_WIDGET_TEXT)s.input_limit=12;
    tw_handle h{};assert(t.runtime.ui.create(o,s,h)==TW_OK);return h;
}
static lv_obj_t* find(lv_obj_t* o,const lv_obj_class_t* type){
    if(lv_obj_check_type(o,type))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* x=find(lv_obj_get_child(o,i),type))return x;
    return nullptr;
}
static void pump(Transport& t,unsigned count=12){
    for(unsigned i=0;i<count;++i){lv_tick_inc(20);t.dispatch(addon_sdk_monotonic_ms());addon_sdk_ui_tick();lv_timer_handler();}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    static uint16_t buf[410*32]{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf,nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();
    static Transport t;static LvglRenderer renderer(t,sim::show_home);
    assert(addon_sdk_attach(t,renderer));tw_owner o{};
    assert(t.runtime.owners.activate("example.test","app",0,0,o)==TW_OK&&t.start(o,true)==TW_OK);
    auto s=make(t,o,TW_WIDGET_SCREEN,{},"SDK Test");
    auto b=make(t,o,TW_WIDGET_BUTTON,s,"Tap");
    auto pw=make(t,o,TW_WIDGET_PASSWORD,s);
    assert(t.runtime.ui.show(o,s)==TW_OK);pump(t);
    assert(renderer.scene_active()&&lv_screen_active()!=home);
    auto* btn=find(lv_screen_active(),&lv_button_class);
    assert(btn);lv_obj_send_event(btn,LV_EVENT_CLICKED,nullptr);pump(t);
    tw_event e{};assert(t.runtime.take_event(o,e)==TW_OK&&same(e.subject,b)&&e.kind==TW_EVENT_CLICK);
    auto* field=find(lv_screen_active(),&lv_textarea_class);assert(field);
    lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr);auto* kb=find(lv_screen_active(),&lv_keyboard_class);assert(kb);
    lv_textarea_set_text(field,"1234");lv_obj_send_event(kb,LV_EVENT_READY,nullptr);pump(t);
    assert(t.runtime.take_event(o,e)==TW_OK&&same(e.subject,pw)&&e.kind==TW_EVENT_SUBMIT);
    assert(!strcmp(e.text.bytes,"1234")&&!strlen(lv_textarea_get_text(field)));
    screenoff();pump(t);
    assert(!t.post_input({})&&addon_sdk_sleep_blocked());
    screenon();pump(t);
    assert(renderer.scene_active());
    // Deep sleep waits for manager engine retirement, not just display cleanup.
    poweroff();assert(!power_is_asleep()&&power_lifecycle_stats().blockers&BlockAddon);
    for(unsigned i=0;i<8;++i){t.dispatch(addon_sdk_monotonic_ms());poweroff();}
    assert(!renderer.has_scene()&&!power_is_asleep());
    assert(t.retire(o,true)==TW_OK);assert(addon_sdk_detach());
    poweroff();assert(power_is_asleep());
}
