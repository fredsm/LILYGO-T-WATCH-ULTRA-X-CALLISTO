#include "../../src/cpu_governor.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/power_manager.h"
#include "../../src/settings_screen.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/startup.hpp"
#include "../../src/sim/mock/hardware.hpp"
#include "Preferences.h"
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"failure line %d: %s\n",__LINE__,#expr);return 1; } } while(0)
namespace {
void windows(unsigned n) {
    while (n--) { lv_tick_inc(CpuGovernor::window_ms);lv_timer_handler(); }
}
void load(unsigned a,unsigned b) { sim::hardware.core_load[0]=a;sim::hardware.core_load[1]=b; }
lv_obj_t* find(lv_obj_t* root,const lv_obj_class_t* type,const char* text=nullptr) {
    if (lv_obj_check_type(root,type)&&(!text||!std::strcmp(lv_label_get_text(root),text))) return root;
    for (unsigned i=0;i<lv_obj_get_child_count(root);++i)
        if (auto* result=find(lv_obj_get_child(root,i),type,text)) return result;
    return nullptr;
}
uint32_t saved() { Preferences p;p.begin("watchpower",true);auto v=p.getUInt("cpu_mhz",240);p.end();return v; }
}
int main() {
    CHECK(CpuGovernor::target(0,0)==80);
    CHECK(CpuGovernor::target(50,30)==80);
    CHECK(CpuGovernor::target(1,51)==160);
    CHECK(CpuGovernor::target(80,0)==160);
    CHECK(CpuGovernor::target(0,81)==240);
    CHECK(CpuGovernor::target(100,1)==240);
    CpuGovernor policy;
    CHECK(policy.evaluate(80,10,90)==240);
    CHECK(policy.evaluate(80,51,5)==160);
    for (int i=0;i<9;++i) CHECK(policy.evaluate(240,1,1)==240);
    CHECK(policy.evaluate(240,1,1)==80);
    for (int i=0;i<9;++i) CHECK(policy.evaluate(240,45,5)==240);
    CHECK(policy.evaluate(240,1,1)==240); // different lower tier resets dwell
    CHECK(policy.evaluate(240,90,1)==240);
    for (int i=0;i<9;++i) CHECK(policy.evaluate(240,30,5)==240);
    CHECK(policy.evaluate(240,30,5,2000)==240); // stale window cannot downshift

    lv_init();auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    sim::initialize_screens(sim::create_clock());power_init();
    CHECK(!cpuAutomaticEnabled() && getCpuFrequency()==240 && getCpuLoad(0)==-1);
    settings_screen_show();
    auto* label=find(lv_screen_active(),&lv_label_class,"CPU Frequency");
    CHECK(label);
    auto* dropdown=find(lv_obj_get_parent(label),&lv_dropdown_class);
    CHECK(dropdown&&lv_dropdown_get_selected(dropdown)==2);
    lv_dropdown_set_selected(dropdown,3);lv_obj_send_event(dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(cpuAutomaticEnabled() && saved()==CPU_AUTO && getCpuFrequency()==240);
    load(10,15);windows(9);CHECK(getCpuFrequency()==240);
    windows(1);CHECK(getCpuFrequency()==80 && getCpuLoad(0)==10 && getCpuLoad(1)==15);
    load(51,2);windows(1);CHECK(getCpuFrequency()==160);
    load(0,81);windows(1);CHECK(getCpuFrequency()==240);
    load(80,0);windows(10);CHECK(getCpuFrequency()==240); // unsafe projected demand
    load(50,0);windows(9);CHECK(getCpuFrequency()==240);
    windows(1);CHECK(getCpuFrequency()==160);
    load(0,25);windows(10);CHECK(getCpuFrequency()==160); // 50% at 80 MHz leaves no margin
    load(0,22);windows(10);CHECK(getCpuFrequency()==80);
    load(100,0);windows(1);CHECK(getCpuFrequency()==240); // direct 80->240
    load(0,0);windows(10);CHECK(getCpuFrequency()==80); // direct 240->80
    // Delayed timer windows never change the clock, even under high injected demand.
    const auto before=cpu_governor_stats();
    load(100,100);
    for(unsigned i=0;i<5;++i){
        lv_tick_inc(2000);lv_timer_handler();
        CHECK(getCpuFrequency()==80&&getCpuLoad(0)==-1);
    }
    CHECK(cpu_governor_stats().consecutive_invalid==5);
    CHECK(cpu_governor_stats().upshifts==before.upshifts&&cpu_governor_stats().downshifts==before.downshifts);
    windows(1);CHECK(getCpuFrequency()==240&&cpu_governor_stats().consecutive_invalid==0);
    load(0,0);windows(9);CHECK(getCpuFrequency()==240);
    lv_tick_inc(2000);lv_timer_handler();CHECK(getCpuFrequency()==240);
    windows(9);CHECK(getCpuFrequency()==240); // invalid sample cleared dwell
    windows(1);CHECK(getCpuFrequency()==80);
    // Transient HAL error leaves clock unchanged and is visible; next high window retries.
    sim::hardware.watch.fail_next_cpu_change();
    load(100,0);windows(1);CHECK(getCpuFrequency()==80&&cpu_governor_stats().failed_changes==1);
    windows(1);CHECK(getCpuFrequency()==240);
    load(0,0);windows(10);CHECK(getCpuFrequency()==80);
    screenoff();load(100,0);windows(1);CHECK(getCpuFrequency()==240); // background demand
    screenon();

    // Fixed mode stops automatic changes; reverting to Auto restarts fresh.
    CHECK(setCpuFrequencyPreference(80));load(99,99);windows(12);
    CHECK(getCpuFrequency()==80 && !cpuAutomaticEnabled() && getCpuLoad(1)==-1 && saved()==80);
    CHECK(setCpuFrequencyPreference(CPU_AUTO));
    load(0,0);windows(10);CHECK(getCpuFrequency()==80);
    lightsleep();CHECK(power_is_asleep() && getCpuLoad(0)==-1);
    load(100,100);windows(12);CHECK(getCpuFrequency()==80);
    power_button_down(10000);power_button_up(10010);
    CHECK(!power_is_asleep()&&getCpuFrequency()==240&&cpuAutomaticEnabled());
    load(0,0);windows(10);CHECK(getCpuFrequency()==80);
    deepsleep();CHECK(power_is_asleep());
    power_button_down(20000);power_tick(23000);power_button_up(23100);
    lv_tick_inc(1501);sim::tick_boot();
    CHECK(!power_is_asleep()&&cpuAutomaticEnabled()&&saved()==CPU_AUTO);
    CHECK(getCpuFrequency()==240);
    CHECK(cpu_governor_stats().valid_windows==0);
    load(15,15);windows(1);CHECK(getCpuFrequency()==240&&getCpuLoad(0)==-1); // boot animation skipped timer windows
    windows(10);CHECK(getCpuFrequency()==80);
    CHECK(setCpuFrequencyPreference(240));load(0,0);windows(12);CHECK(getCpuFrequency()==240);
    // A retained controller blocks sleep so the temporary clock can scale.
    CHECK(setCpuFrequencyPreference(160));
    CHECK(bluetooth_manager_set_powered(true));
    auto adaptive=power_options();
    adaptive.adaptive_cpu=true;adaptive.minutes=5;
    power_set_options(adaptive);
    power_set_save_enabled(true);
    power_set_autolock_timeout(0,millis());
    power_set_screenoff_timeout(60000,millis());
    load(10,10);
    lv_tick_inc(300000);power_tick(millis());
    CHECK(cpu_governor_stats().temporary && getPreferredCpuFrequency()==160);
    for(unsigned i=0;i<10;++i){lv_tick_inc(500);power_tick(millis());}
    CHECK(getCpuFrequency()==80 && !cpuAutomaticEnabled() && saved()==160);
    sim::hardware.core_load[1]=90;
    lv_tick_inc(500);power_tick(millis());
    CHECK(getCpuFrequency()==240);
    sim::hardware.core_load[1]=10;
    CHECK(ble_stack_acquire());
    lv_tick_inc(500);power_tick(millis());
    CHECK(cpu_governor_stats().smart_boosts>0);
    ble_stack_release();
    sim::hardware.watch.fail_next_cpu_change();
    screenon();
    CHECK(cpu_governor_stats().restore_pending && saved()==160);
    lv_tick_inc(500);power_tick(millis());
    CHECK(getCpuFrequency()==160 && !cpu_governor_stats().temporary);
    CHECK(cpu_governor_stats().smart_restores>0);
    lv_tick_inc(300000);power_tick(millis());
    CHECK(cpu_governor_stats().temporary);
    CHECK(setCpuFrequencyPreference(80));
    CHECK(!cpu_governor_stats().temporary && saved()==80);
    lv_tick_inc(500);power_tick(millis());
    CHECK(cpu_governor_stats().temporary);
    power_set_save_enabled(false);
    CHECK(!cpu_governor_stats().temporary && getCpuFrequency()==80);
    CHECK(bluetooth_manager_set_powered(false));
    return 0;
}
