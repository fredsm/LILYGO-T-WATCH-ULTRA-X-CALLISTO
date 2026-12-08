#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/vault_manager.h"
#include "../../src/memory_manager.h"
#include "../../src/vault_screen.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include "../../src/power_manager.h"
#include "../../src/shortcut_registry.h"
#include <lvgl.h>
#include <array>
#include <cassert>
#include <cstring>
static lv_obj_t* label(lv_obj_t* o,const char* t){
    if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),t))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* found=label(lv_obj_get_child(o,i),t))return found;
    return nullptr;
}
static lv_obj_t* field(lv_obj_t* o,const char* hint){
    if(lv_obj_check_type(o,&lv_textarea_class)&&!strcmp(lv_textarea_get_placeholder_text(o),hint))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* found=field(lv_obj_get_child(o,i),hint))return found;
    return nullptr;
}
static void pump(){for(unsigned i=0;i<20;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
int main(){
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();pump();
    assert(tool_catalog_open(ToolId::Vault));pump();assert(vault_screen_is_active()&&label(lv_screen_active(),"Create Vault"));
    assert(vault::create("a strong test passphrase")==vault::Result::Ok);
    vault_screen_show();pump();assert(label(lv_screen_active(),"UNLOCKED"));
    assert(tw_memory::stats(MemoryOwner::VaultUI).bytes==0);
    auto* add=label(lv_screen_active(),"New record");assert(add);
    sim_heap_mock::fail_psram=true;
    lv_obj_send_event(lv_obj_get_parent(add),LV_EVENT_CLICKED,nullptr);pump();
    assert(label(lv_screen_active(),"Not enough PSRAM for Vault."));
    assert(tw_memory::stats(MemoryOwner::VaultUI).bytes==0);
    sim_heap_mock::fail_psram=false;
    lv_obj_send_event(lv_obj_get_parent(add),LV_EVENT_CLICKED,nullptr);pump();
    assert(tw_memory::stats(MemoryOwner::VaultUI).bytes>0);
    assert(field(lv_screen_active(),"Reference (optional: tool-feature-item)"));
    assert(vault_screen_back());pump();assert(tw_memory::stats(MemoryOwner::VaultUI).bytes==0);
    auto click=[](const char* title){auto* l=label(lv_screen_active(),title);assert(l);lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);pump();};
    click("Change master passphrase");
    auto fill=[](const char* current,const char* next,const char* confirmation){
        auto* a=field(lv_screen_active(),"Current master passphrase");
        auto* b=field(lv_screen_active(),"New master passphrase");
        auto* c=field(lv_screen_active(),"Confirm new passphrase");
        assert(a&&b&&c);
        assert(lv_textarea_get_password_mode(a)&&lv_textarea_get_password_mode(b)&&lv_textarea_get_password_mode(c));
        lv_textarea_set_text(a,current);lv_textarea_set_text(b,next);lv_textarea_set_text(c,confirmation);
    };
    fill("a strong test passphrase","004123","004124");
    click("Save new passphrase");
    assert(label(lv_screen_active(),"Passphrases did not match."));
    fill("wrong old passphrase","004123","004123");
    click("Save new passphrase");
    assert(label(lv_screen_active(),"Wrong passphrase or damaged Vault"));
    fill("a strong test passphrase","004123","004123");
    click("Save new passphrase");
    assert(label(lv_screen_active(),"Master passphrase changed."));
    assert(tw_memory::stats(MemoryOwner::VaultUI).bytes==0);
    assert(vault_screen_back());pump();assert(vault::state()==vault::State::PermittedLock);
    assert(tool_catalog_open(ToolId::Vault));pump();assert(label(lv_screen_active(),"PERMITTED LOCK"));
    assert(vault::unlock("a strong test passphrase")==vault::Result::Authentication);
    assert(vault::unlock("004123")==vault::Result::Ok);
    screenoff();assert(vault::state()==vault::State::PermittedLock);
    screenon();assert(vault::set_locked()==vault::Result::Ok);
    vault_screen_show();pump();assert(label(lv_screen_active(),"LOCKED"));
}
