#include "../../src/power_manager.h"
#include "../../src/battery_leaf.h"
#include "../../src/event_manager.h"
#include "../../src/motion_wake.h"
#include "../../src/meshtastic.h"
#include "../../src/gps_manager.h"
#include "../../src/bluetooth_manager.h"
#include "../../src/ble_link_power.h"
#include "../../src/mouse_hid.h"
#include "../../src/usb_sd.h"
#include "../../src/audio_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/radio_manager.h"
#include "../../src/radio_power.h"
#include "../../src/radio_control.h"
#include "../../src/wifi_manager.h"
#include "../../src/wifi_creds.h"
#include "../../src/alarm.h"
#include "../../src/timer_screen.h"
#include "../../src/stopwatch_screen.h"
#include "../../src/status_cache.h"
#include "LilyGoLib.h"
void clock_screen_get_local_time(struct tm*);
#include "../../src/settings_screen.h"
#include "../../src/pin_lock_screen.h"
#include "esp32-hal-tinyusb.h"
#include "SD.h"
#include "WiFi.h"
#include "esp_wifi.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/startup.hpp"
#include "../../src/sim/mock/hardware.hpp"
#include <array>
#include <cstdio>
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"failure at %d: %s\n", __LINE__, #expr); return 1; } } while (0)
static lv_obj_t* find_timer(lv_obj_t* root,const char* name) {
    if (lv_obj_check_type(root,&lv_label_class) &&
        std::strcmp(lv_label_get_text(root),name)==0) {
        auto* row=lv_obj_get_parent(root);
        for (uint32_t i=0;i<lv_obj_get_child_count(row);++i) {
            auto* child=lv_obj_get_child(row,i);
            if (lv_obj_check_type(child,&lv_dropdown_class)) return child;
        }
    }
    for (uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if (auto* result=find_timer(lv_obj_get_child(root,i),name)) return result;
    return nullptr;
}
static lv_obj_t* find_action(lv_obj_t* root,const char* name){
    if(lv_obj_check_type(root,&lv_label_class)&&!std::strcmp(lv_label_get_text(root),name))
        return lv_obj_get_child(lv_obj_get_parent(root),1);
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* result=find_action(lv_obj_get_child(root,i),name))return result;
    return nullptr;
}
int main() {
    MotionDetector detector;
    CHECK(!detector.sample(0,0,1,0,true));
    CHECK(!detector.sample(1,0,0,300,true)); // ignore blanking movement
    CHECK(!detector.sample(0,0,1,800,true));
    CHECK(!detector.sample(0.01f,0,1,900,true));
    CHECK(detector.sample(0,1,0,1000,true)); // rotation at constant magnitude
    detector.reset();
    CHECK(!detector.sample(0,0,1,1500,true));
    CHECK(!detector.sample(0.2f,0,0.98f,1800,true));
    CHECK(!detector.sample(0.4f,0,0.92f,2100,true));
    CHECK(detector.sample(0.6f,0,0.8f,2400,true));
    CHECK(!detector.sample(0,1,0,4000,true)); // stale reference
    lv_init();
    auto* d=lv_display_create(410,502);
    static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    sim::initialize_screens(sim::create_clock());
    power_init();
    CHECK(power_get_screenoff_timeout()==60000);
    // Interrupt failure and retry across millis() rollover, then two silent wakes.
    clock_screen_set_motion_wake(true);
    motion_sim_available(false);
    constexpr uint32_t attempt=0xfffffff0u;
    motion_set_idle(true,attempt);
    CHECK(!motion_requires_polling() && !std::strcmp(motion_stats().profile,"IRQ unavailable"));
    CHECK(!motion_interrupt_armed());
    const auto failed=motion_stats().failures;
    motion_sim_available(true);
    motion_set_idle(true,attempt+59999u);
    CHECK(!motion_requires_polling() && motion_stats().failures==failed);
    motion_set_idle(true,attempt+60000u);
    CHECK(motion_interrupt_armed() && !motion_requires_polling() && !std::strcmp(motion_stats().profile,"Interrupt"));
    const auto arms=motion_stats().arms;
    CHECK(motion_prepare_sleep() && !motion_finish_sleep());
    CHECK(motion_prepare_sleep() && !motion_finish_sleep());
    CHECK(motion_stats().arms==arms);
    // A latched level without a new edge blocks re-entry but only a matching
    // FIFO event can wake the screen. Retry reads are rate limited.
    motion_sim_latched_irq(false);
    CHECK(motion_requires_polling() && !motion_prepare_sleep());
    CHECK(!motion_sample(100,true) && !motion_requires_polling());
    motion_sim_latched_irq(true);
    CHECK(!motion_sample(199,true) && motion_requires_polling());
    CHECK(motion_sample(200,true) && !motion_requires_polling());
    CHECK(motion_prepare_sleep());
    motion_sim_latched_irq(false);CHECK(!motion_finish_sleep());
    CHECK(motion_prepare_sleep());
    motion_sim_latched_irq(true);CHECK(motion_finish_sleep());
    CHECK(!motion_sample(300,true) && motion_stats().arms==arms);
    // A full hour of quiet and repeated motion must not churn registration.
    const auto before=motion_stats();
    for(uint32_t minute=1;minute<=60;++minute)motion_set_idle(true,minute*60000u);
    for(uint32_t i=0;i<100;++i){
        motion_sim_latched_irq(true);
        CHECK(motion_finish_sleep(true));
        motion_set_idle(true,3600000u+6000*i);
    }
    CHECK(motion_stats().arms==arms && motion_stats().recoveries==before.recoveries);
    CHECK(motion_stats().irq_wakes==before.irq_wakes+100);
    CHECK(motion_stats().event_bursts>before.event_bursts);
    CHECK(motion_stats().events==before.events+100);
    // A shared GPIO wake cannot by itself illuminate the screen.
    for(unsigned i=0;i<3;++i){
        motion_sim_latched_irq(false);
        CHECK(!motion_finish_sleep(true));
        motion_set_idle(true,4200000u+i);
    }
    CHECK(motion_stats().unmatched_wakes==before.unmatched_wakes+3);
    CHECK(motion_stats().source_changes==before.source_changes+1);
    CHECK(motion_stats().recoveries==before.recoveries+1 && !motion_requires_polling());
    CHECK(!std::strcmp(motion_stats().profile,"IRQ unavailable"));
    motion_set_idle(true,4260001);
    CHECK(motion_stats().arms==arms);
    motion_set_idle(true,4260002);
    CHECK(motion_stats().arms==arms+1 && !motion_requires_polling());
    // Lost sensor configuration after an event is detected at the next check.
    motion_sim_event();CHECK(motion_sample(4260003,true));
    motion_sim_configured(false);
    motion_set_idle(true,4261002);
    CHECK(motion_stats().recoveries==before.recoveries+2 && !motion_requires_polling());
    motion_set_idle(true,4321002);
    CHECK(motion_stats().arms==arms+2 && !motion_requires_polling());
    motion_sim_event();
    CHECK(motion_requires_polling() && !motion_prepare_sleep());
    CHECK(motion_sample(0,true) && !motion_sample(0,true));
    clock_screen_set_motion_wake(false);
    motion_sim_event();
    CHECK(!motion_sample(0,true) && !std::strcmp(motion_stats().profile,"Off"));
    motion_set_idle(false,0);
    clock_screen_set_motion_wake(true);
    CHECK(!std::strcmp(motion_stats().profile,"Normal 10 Hz"));
    motion_sim_latched_irq(false);
    CHECK(!motion_prepare_sleep() && !std::strcmp(motion_stats().profile,"Normal 10 Hz"));
    CHECK(!motion_requires_polling());
    // A motion-only IRQ test never generates a watch glance. Require both
    // a physical edge and the selected event. A stationary test is inconclusive.
    {
        motion_reset_selection();
        motion_sim_available(false);
        motion_set_idle(true,millis());
        CHECK(motion_prepare_sleep() && !motion_interrupt_armed());
        CHECK(!motion_finish_sleep());
        motion_set_idle(false,millis());
        motion_sim_available(true);
        const auto initial_changes=motion_stats().source_changes;
        const auto base=millis();
        auto pose=[](uint32_t now,bool upright){
            motion_sim_sample(upright?1.f:0.f,0,upright?0.f:1.f);
            return motion_sample(now,false);
        };
        motion_test_start();
        CHECK(!pose(base+800,false) && motion_stats().sensor_id==48 && motion_stats().testing && !motion_prepare_sleep());
        CHECK(!motion_sample(base+8800,false));
        CHECK(motion_stats().test_event_ms==UINT32_MAX);
        CHECK(!pose(base+9200,false) && !motion_stats().testing);
        CHECK(motion_stats().source_changes==initial_changes);
        motion_test_start();
        CHECK(!pose(base+800,false));
        motion_sim_edge();motion_sim_event();
        CHECK(!motion_sample(base+1300,false));
        motion_sim_sample(0.9063f,0,0.4226f); // 65 degrees after the IRQ
        CHECK(!motion_sample(base+1700,false));
        CHECK(motion_stats().verified && motion_stats().test_event_ms==500);
        motion_test_start();
        CHECK(!pose(base+800,false));
        motion_sim_edge();
        CHECK(!motion_sample(base+8800,false));
        CHECK(!pose(base+9200,true) && motion_stats().source_changes==initial_changes+1);
        CHECK(!motion_stats().verified && motion_stats().test_edges==1);
        motion_test_start();
        CHECK(!pose(base+800,false) && motion_stats().sensor_id==143);
        motion_sim_edge();motion_sim_event();
        CHECK(!motion_sample(base+1300,false));
        CHECK(!pose(base+1700,true) && motion_stats().verified && motion_stats().test_events==1);
        motion_test_start();motion_test_cancel();
        CHECK(!motion_stats().testing && !std::strcmp(motion_stats().profile,"Normal 10 Hz"));
        motion_reset_selection();
        motion_set_idle(true,base);
        CHECK(motion_stats().sensor_id==48 && !motion_requires_polling());
        CHECK(motion_prepare_sleep());
        CHECK(!motion_finish_sleep());
        motion_set_idle(false,base);
    }
    // Legacy/missing setting stays at the default. Explicit saved values reload.
    SD.mkdir("/Settings");
    { auto f=SD.open("/Settings/settings.txt",FILE_WRITE);f.print("dim_timeout_idx=0\n"); }
    settings_screen_load();CHECK(power_get_screenoff_timeout()==60000);
    { auto f=SD.open("/Settings/settings.txt",FILE_WRITE);f.print("screenoff_timeout_idx=2\n"); }
    settings_screen_load();CHECK(power_get_screenoff_timeout()==300000);
    { auto f=SD.open("/Settings/settings.txt",FILE_WRITE);f.print("screenoff_timeout_idx=0\n"); }
    settings_screen_load();CHECK(power_get_screenoff_timeout()==0);
    { auto f=SD.open("/Settings/settings.txt",FILE_WRITE);f.print("screenoff_timeout_idx=99\n"); }
    settings_screen_load();CHECK(power_get_screenoff_timeout()==60000);
    // Preserve watch-face presentation when recovery isolates the SD.
    {auto f=SD.open("/Settings/settings.txt",FILE_WRITE);f.print("show_secs=0\nscreenoff_timeout_idx=99\n");}
    settings_screen_load();
    settings_screen_show();
    auto* seconds=find_action(lv_screen_active(),"Display Seconds");
    CHECK(seconds&&!lv_obj_has_state(seconds,LV_STATE_CHECKED));
    // Simulate a fresh default widget while SD is unavailable.
    lv_obj_add_state(seconds,LV_STATE_CHECKED);
    storage_media_removed();
    settings_screen_load();
    CHECK(!lv_obj_has_state(seconds,LV_STATE_CHECKED));
    storage_media_inserted();
    auto* dropdown=find_timer(lv_screen_active(),"Screen Off");
    auto* lock_dropdown=find_timer(lv_screen_active(),"Auto Lock");
    CHECK(lock_dropdown && lv_dropdown_get_selected(lock_dropdown)==0 && power_get_autolock_timeout()==300000);
    CHECK(dropdown && lv_dropdown_get_selected(dropdown)==0);
    for(auto* control : {dropdown,lock_dropdown}){
        auto* label=lv_obj_get_child(lv_obj_get_parent(control),0);
        CHECK(lv_obj_get_style_text_font(label,LV_PART_MAIN)==&lv_font_montserrat_20);
    }
    lv_dropdown_set_selected(dropdown,1);
    lv_obj_send_event(dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(power_get_screenoff_timeout()==300000);
    CHECK(sim_sd_files.at("/Settings/settings.txt")->find("screenoff_idle_secs=300\n")!=std::string::npos);
    lv_dropdown_set_selected(lock_dropdown,1);
    lv_obj_send_event(lock_dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(power_get_autolock_timeout()==3600000);
    CHECK(sim_sd_files.at("/Settings/settings.txt")->find("autolock_idle_secs=3600\n")!=std::string::npos);
    power_set_autolock_timeout(0,0);
    settings_screen_load();CHECK(power_get_autolock_timeout()==3600000 && power_get_screenoff_timeout()==300000);
    lv_dropdown_set_selected(dropdown,0);
    lv_obj_send_event(dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(power_get_screenoff_timeout()==60000);
    lv_dropdown_set_selected(lock_dropdown,2);
    lv_obj_send_event(lock_dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(power_get_autolock_timeout()==0);
    auto* motion=find_action(lv_screen_active(),"Motion Wake");
    // Motion has a value label before the switch.
    CHECK(motion && lv_obj_check_type(motion,&lv_label_class));
    auto* toggle=lv_obj_get_child(lv_obj_get_parent(motion),2);
    CHECK(lv_obj_check_type(toggle,&lv_switch_class));
    lv_obj_clear_state(toggle,LV_STATE_CHECKED);
    lv_obj_send_event(toggle,LV_EVENT_VALUE_CHANGED,nullptr);
    screenoff();CHECK(!power_motion_wake(1) && power_screen_off());
    screenon();lv_obj_add_state(toggle,LV_STATE_CHECKED);
    lv_obj_send_event(toggle,LV_EVENT_VALUE_CHANGED,nullptr);
    auto* previous=lv_screen_active();
    instance.setBrightness(1);
    CHECK(power_motion_wake(2) && lv_screen_active()==previous);
    CHECK(sim::hardware.watch.brightness()==settings_get_brightness());
    screenoff();CHECK(power_motion_wake(3));
    CHECK(!power_screen_off() && lv_screen_active()==previous);
    settings_screen_show();
    auto* settings=lv_screen_active();
    auto* save=find_action(settings,"Smart Power");
    CHECK(save && lv_obj_check_type(save,&lv_switch_class) && !power_save_enabled());
    CHECK(!find_action(settings,"Layout Manager") && !find_action(settings,"Add-on Manager"));
    CHECK(!find_action(settings,"Wi-Fi power saving") && !find_action(settings,"Start after"));
    auto* row=lv_obj_get_parent(save);
    CHECK(lv_obj_get_style_text_font(lv_obj_get_child(row,0),LV_PART_MAIN)==&lv_font_montserrat_20);
    CHECK(lv_obj_get_style_text_font(lv_obj_get_child(row,2),LV_PART_MAIN)==&lv_font_montserrat_20);
    auto* show=lv_obj_get_child(row,3);
    CHECK(!std::strcmp(lv_label_get_text(lv_obj_get_child(show,0)),"Show"));
    lv_obj_update_layout(settings);
    lv_area_t title_area,state_area;
    lv_obj_get_coords(lv_obj_get_child(row,0),&title_area);
    lv_obj_get_coords(lv_obj_get_child(row,2),&state_area);
    CHECK(title_area.x2<state_area.x1);
    lv_obj_send_event(show,LV_EVENT_CLICKED,nullptr);
    auto* details=lv_screen_active();
    CHECK(details!=settings && settings_screen_is_active() && !power_save_enabled());
    auto* hint=lv_obj_get_child(details,1);
    CHECK(std::strstr(lv_label_get_text(hint),"Awake"));
    CHECK(find_action(details,"Start after") && find_action(details,"Reduce idle polling"));
    CHECK(find_action(details,"Wi-Fi power saving") && find_action(details,"Bluetooth power saving"));
    CHECK(settings_power_back() && lv_screen_active()==settings);
    CHECK(!settings_power_back() && !power_save_enabled());
    lv_obj_add_state(save,LV_STATE_CHECKED);
    lv_obj_send_event(save,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(power_save_enabled());
    power_set_save_enabled(false);
    settings_screen_load();
    CHECK(power_save_enabled() && lv_obj_has_state(save,LV_STATE_CHECKED));
    CHECK(std::strstr(lv_label_get_text(hint),"Saves power"));
    lv_dropdown_set_selected(dropdown,2);
    lv_obj_send_event(dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(std::strstr(lv_label_get_text(hint),"Never"));
    lv_dropdown_set_selected(dropdown,0);
    lv_obj_send_event(dropdown,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(std::strstr(lv_label_get_text(hint),"15 idle minutes"));
    CHECK(!settings_panel_set("save_minutes",12));
    CHECK(settings_panel_set("save_minutes",1));
    CHECK(!std::strcmp(lv_label_get_text(hint),"Saves power after 1 idle minute"));
    auto temporary=power_options();
    temporary.minutes=15;
    power_set_options(temporary);
    settings_screen_load();
    CHECK(power_options().delay()==60000u);
    CHECK(!settings_panel_set("save_poll",2));
    CHECK(find_action(details,"Adaptive CPU") && !power_options().adaptive_cpu);
    CHECK(!settings_panel_set("save_cpu",2));
    CHECK(settings_panel_set("save_cpu",1));
    settings_screen_load();
    CHECK(power_options().adaptive_cpu && settings_panel_set("save_cpu",0));
    CHECK(!settings_panel_set("save_light",0));
    CHECK(!power_options().lora_rx && !settings_panel_set("save_lora_rx",2));
    CHECK(settings_panel_set("save_lora_rx",1) && power_options().lora_rx);
    CHECK(settings_panel_set("save_lora_rx",0) && !power_options().lora_rx);
    CHECK(power_options().gps && settings_panel_set("save_gps",0));
    CHECK(!settings_panel_set("save_gps",2));
    CHECK(power_options().nfc && settings_panel_set("save_nfc",0));
    CHECK(settings_panel_set("save_minutes",5) && settings_panel_set("save_poll",0));
    settings_screen_load();
    CHECK(power_options().minutes==5 && !power_options().polling && !power_options().nfc);
    CHECK(!power_options().gps && settings_panel_set("save_gps",1));
    CHECK(settings_panel_set("save_nfc",1));
    CHECK(settings_panel_set("save_minutes",15) && settings_panel_set("save_poll",1));
    WiFi.mode(WIFI_STA);WiFi.connected=true;WiFi.setSleep(false);
    CHECK(settings_panel_set("save_wifi",0));
    power_set_screenoff_timeout(0,100);
    power_tick(900099);
    CHECK(!power_screen_off() && power_mode()==PowerMode::Awake);
    power_tick(900100);
    CHECK(power_screen_off() && !power_is_asleep() && power_mode()==PowerMode::Saving);
    CHECK(power_get_screenoff_timeout()==0 && WiFi.connected && WiFi.modem_sleep && !WiFi.modem_max && !power_idle_allowed());
    CHECK(radio_control_nfc_saving());
    CHECK(!std::strcmp(motion_stats().profile,"Interrupt"));
    const auto prior_glances=power_lifecycle_stats().motion_glances;
    const auto prior_panel=power_lifecycle_stats();
    motion_sim_event();power_tick(900101);
    CHECK(!power_screen_off() && !std::strcmp(motion_stats().profile,"Interrupt"));
    CHECK(power_mode()==PowerMode::Saving && radio_control_nfc_saving());
    CHECK(battery_leaf::inset()==24 && power_motion_glance());
    CHECK(battery_leaf::icon(true)->data!=battery_leaf::icon(false)->data);
    CHECK(power_lifecycle_stats().motion_glances==prior_glances+1);
    CHECK(power_lifecycle_stats().motion_display_requests==prior_panel.motion_display_requests+1);
    CHECK(power_lifecycle_stats().motion_display_restores==prior_panel.motion_display_restores+1);
    CHECK(!power_note_display_activity(900102,2000));
    motion_sim_event();power_tick(905100);
    CHECK(!power_screen_off() && power_lifecycle_stats().motion_glance);
    power_tick(905101);
    CHECK(power_screen_off() && radio_control_nfc_saving() && power_mode()==PowerMode::Saving);
    CHECK(!power_motion_wake(905150));
    CHECK(power_motion_wake(906000));
    CHECK(power_note_display_activity(906050,10));
    CHECK(!power_motion_glance() && !power_lifecycle_stats().motion_glance && !std::strcmp(motion_stats().profile,"Normal 10 Hz"));
    CHECK(!radio_control_nfc_saving());
    CHECK(settings_panel_set("save_wifi",1));
    CHECK(power_mode()==PowerMode::Awake && power_get_screenoff_timeout()==0);
    power_set_screenoff_timeout(60000,100);
    const auto cpu=getCpuFrequency();
    WiFi.mode(WIFI_STA);WiFi.connected=true;WiFi.setSleep(false);
    power_note_activity(100);
    power_tick(60100);
    CHECK(power_motion_wake(899999));
    CHECK(!power_lifecycle_stats().motion_glance);
    power_tick(900099);
    CHECK(!power_screen_off() && power_mode()==PowerMode::Awake);
    // Normal wake reset the activity deadline. Establish a new idle
    // interval to exercise the active Smart Power path independently.
    power_note_activity(100);
    power_tick(60100);
    power_tick(900100);
    CHECK(power_mode()==PowerMode::Saving && radio_control_nfc_saving());
    CHECK(power_back_button_down(900101));power_back_button_up(900102);
    CHECK(power_mode()==PowerMode::Awake && !power_lifecycle_stats().motion_glance);
    power_note_activity(100);
    power_tick(60100);
    power_tick(900099);
    CHECK(power_screen_off() && !power_idle_allowed() && !power_is_asleep());
    lv_tick_inc(5000); // expire any startup tool cooldown on the simulator clock
    power_tick(900100);
    CHECK(WiFi.modem_max);
    CHECK(power_idle_allowed() && !power_is_asleep() && WiFi.getMode()==WIFI_STA);
    CHECK(WiFi.modem_sleep && WiFi.connected);
    const auto idle_wifi=radio_power_status(RadioKind::Wifi);
    CHECK(idle_wifi.powered && idle_wifi.can_reduce && !idle_wifi.can_suspend);
    CHECK(idle_wifi.state==RadioPowerState::Reduced && idle_wifi.mode==RadioMode::Auto);
    CHECK(!radio_power_request(RadioKind::Gps,RadioPowerAction::Suspend,RadioPowerReason::Idle));
    CHECK(gps_manager_acquire(GpsClient::Manual));
    power_tick(900600);
    CHECK(power_mode()==PowerMode::Saving);
    CHECK(!power_idle_allowed() && WiFi.modem_sleep && gps_manager_powered());
    gps_manager_release(GpsClient::Manual);
    CHECK(radio_session_begin(RadioSession::Panel));
    CHECK(!WiFi.modem_sleep && WiFi.connected);
    CHECK(radio_power_status(RadioKind::Wifi).last_wake==RadioPowerReason::Panel);
    power_tick(900601);
    CHECK(power_mode()==PowerMode::Awake);
    CHECK(!power_idle_allowed() && !WiFi.modem_sleep);
    radio_session_end(RadioSession::Panel);
    power_tick(901100);
    CHECK(power_mode()==PowerMode::Saving);
    CHECK(power_idle_allowed() && getCpuFrequency()==cpu);
    CHECK(WiFi.modem_sleep && !WiFi.modem_max);
    CHECK(radio_power_status(RadioKind::Wifi).cooldown_ms==5000);
    lv_tick_inc(5000);
    power_tick(901600);
    CHECK(WiFi.modem_max);
    // A routine request wakes MAX to Normal even between two UI ticks.
    WifiTemporaryLease lease;
    CHECK(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::Connected);
    CHECK(WiFi.modem_sleep && !WiFi.modem_max && !power_idle_allowed() && WiFi.connected);
    wifi_manager_close_temporary(lease);
    lv_tick_inc(4999);
    const auto reduce=[](){return radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle);};
    CHECK(reduce() && !WiFi.modem_max);
    CHECK(radio_job_begin(RadioJob::Maps));
    radio_job_end(RadioJob::Maps);
    lv_tick_inc(4999);
    CHECK(reduce() && !WiFi.modem_max);
    lv_tick_inc(1);
    CHECK(reduce() && WiFi.modem_max);
    power_tick(902100);
    CHECK(WiFi.modem_sleep && WiFi.connected && power_idle_allowed());
    WiFi.mode(WIFI_MODE_AP);
    power_tick(902600);
    CHECK(!power_idle_allowed());
    WiFi.mode(WIFI_STA);WiFi.connected=true;WiFi.setSleep(false);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    power_tick(903100);
    CHECK(power_mode()==PowerMode::Saving);
    CHECK(!power_idle_allowed());
    radio_job_end(RadioJob::TimeSync);
    power_tick(903600);
    CHECK(power_idle_allowed());
    screenon();
    CHECK(!power_idle_allowed() && WiFi.getMode()==WIFI_STA && WiFi.modem_sleep);
    // The normal station baseline also applies with the master off.
    power_set_save_enabled(false);
    WiFi.setSleep(false);
    power_note_activity(millis());
    CHECK(WiFi.modem_sleep && WiFi.connected);
    power_set_save_enabled(true);
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::On);
    CHECK(radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(WiFi.modem_sleep && WiFi.connected);
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Off);
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(!radio_job_begin(RadioJob::Maps));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    radio_power_wifi_stopped();
    WiFi.setSleep(true);
    const auto writes=WiFi.power_changes;
    for(auto job:{RadioJob::Weather,RadioJob::TimeSync,RadioJob::Maps,RadioJob::ApiClient}){
        CHECK(radio_job_begin(job));
        CHECK(WiFi.modem_sleep && !WiFi.modem_max);
        radio_job_end(job);
    }
    CHECK(WiFi.power_changes==writes);
    for(auto job:{RadioJob::WifiDiscovery,RadioJob::WifiMonitor}){
        CHECK(radio_job_begin(job));
        CHECK(!WiFi.modem_sleep);
        power_note_activity(millis());
        CHECK(!WiFi.modem_sleep);
        radio_job_end(job);
        CHECK(WiFi.modem_sleep && !WiFi.modem_max);
    }
    CHECK(radio_session_begin(RadioSession::ESPNow));
    CHECK(!WiFi.modem_sleep);
    radio_session_end(RadioSession::ESPNow);
    CHECK(WiFi.modem_sleep);
    // Override a stale maximum sleep setting with the explicit PM policy.
    WiFi.modem_max=true;WiFi.modem_sleep=true;
    CHECK(radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(WiFi.modem_sleep && !WiFi.modem_max);
    const auto verified=radio_power_status(RadioKind::Wifi);
    CHECK(!std::strcmp(verified.actual,"Normal") && !std::strcmp(verified.requested,verified.actual));
    CHECK(radio_job_begin(RadioJob::TimeSync));
    CHECK(WiFi.modem_sleep);
    radio_job_end(RadioJob::TimeSync);
    power_note_activity(millis());
    CHECK(WiFi.modem_sleep && !WiFi.modem_max);
    static_assert(WifiPower::listen_beacons==10,"Station listen interval");
    static_assert(WifiPower::remaining(999,UINT32_MAX-4000,5000)==0,"Cooldown wraps");
    lv_tick_inc(5000);
    CHECK(reduce() && WiFi.modem_max);
    lv_tick_inc(1200);
    const auto before_loss=radio_power_status(RadioKind::Wifi);
    CHECK(before_loss.reduced_ms>=1200 && before_loss.normal_ms>=4999);
    WiFi.connected=false;
    CHECK(radio_power_request(RadioKind::Wifi,RadioPowerAction::Restore,RadioPowerReason::Normal));
    CHECK(!WiFi.modem_max && WiFi.modem_sleep);
    WiFi.connected=true;
    CHECK(reduce() && !WiFi.modem_max);
    const auto recovery=radio_power_status(RadioKind::Wifi);
    CHECK(recovery.fallbacks==before_loss.fallbacks+1 && recovery.fallback_ms==300000);
    lv_tick_inc(299999);
    CHECK(reduce() && !WiFi.modem_max);
    lv_tick_inc(1);
    WiFi.fail_power_change=true;
    CHECK(reduce() && !WiFi.modem_max); // failed MAX falls back to verified Normal
    CHECK(radio_power_status(RadioKind::Wifi).fallbacks==recovery.fallbacks+1);
    WiFi.setSleep(false);
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(radio_power_status(RadioKind::Wifi).failures && WiFi.connected && !WiFi.modem_sleep);
    const auto errors=radio_power_status(RadioKind::Wifi).failures;
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(radio_power_status(RadioKind::Wifi).failures==errors);
    WiFi.fail_power_change=false;
    lv_tick_inc(501);
    sim_wifi_ignore_write=true;
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(!std::strcmp(radio_power_status(RadioKind::Wifi).last_error,"Modem verify failed"));
    sim_wifi_ignore_write=false;
    lv_tick_inc(1001);
    CHECK(reduce() && WiFi.modem_sleep && !WiFi.modem_max);
    lv_tick_inc(WifiPower::fallback_ms);
    CHECK(reduce() && WiFi.modem_max);
    sim_wifi_fail_read=true;
    CHECK(!radio_power_request(RadioKind::Wifi,RadioPowerAction::Restore,RadioPowerReason::Input));
    CHECK(!std::strcmp(radio_power_status(RadioKind::Wifi).actual,"Unknown"));
    sim_wifi_fail_read=false;
    radio_power_wifi_stopped();
    CHECK(radio_power_request(RadioKind::Wifi,RadioPowerAction::Restore,RadioPowerReason::Input));
    CHECK(WiFi.modem_sleep);
    // Retry an opted-in link after 15, then 30 seconds, including millis wrap.
    CHECK(wifi_creds_set_autoconnect(true,false));
    WiFi.setAutoReconnect(true);
    const uint32_t lost=UINT32_MAX-1000;
    const auto retries=WiFi.reconnect_calls;
    wifi_manager_idle_link(true,lost-1);
    CHECK(!WiFi.getAutoReconnect());
    WiFi.connected=false;
    wifi_manager_idle_link(true,lost);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    wifi_manager_idle_link(false,lost+1000u);
    CHECK(!WiFi.getAutoReconnect() && wifi_manager_idle_retry_ms(lost+1000u)==14000);
    radio_job_end(RadioJob::TimeSync);
    wifi_manager_idle_link(true,lost+14999u);
    CHECK(WiFi.reconnect_calls==retries);
    wifi_manager_idle_link(true,lost+15000u);
    wifi_manager_idle_link(true,lost+44999u);
    CHECK(WiFi.reconnect_calls==retries+1);
    wifi_manager_idle_link(true,lost+45000u);
    CHECK(WiFi.reconnect_calls==retries+2);
    CHECK(radio_job_begin(RadioJob::Weather));
    wifi_manager_idle_link(false,lost+46000u);
    radio_job_end(RadioJob::Weather);
    wifi_manager_idle_link(false,lost+46001u);
    CHECK(WiFi.getAutoReconnect() && WiFi.reconnect_calls==retries+3);
    WiFi.connected=true;
    wifi_manager_idle_link(true,lost+47000u);
    WiFi.connected=false;
    wifi_manager_idle_link(true,lost+48000u);
    CHECK(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::Timeout);
    CHECK(wifi_manager_idle_retry_ms(lost+49000u)==14000 && !radio_job_busy());
    sim_wifi_reconnect_success=true;
    CHECK(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::Connected);
    wifi_manager_close_temporary(lease);
    CHECK(WiFi.connected && WiFi.modem_sleep);
    sim_wifi_reconnect_success=false;
    wifi_manager_idle_link(true,lost+50000u);
    // The link may drop in the gap between the last idle check and wake.
    WiFi.connected=false;
    sim_wifi_reconnect_error=true;
    wifi_manager_idle_link(false,lost+51000u);
    CHECK(wifi_manager_idle_retry_ms(lost+51000u)==15000);
    sim_wifi_reconnect_error=false;
    wifi_manager_idle_link(false,lost+65999u);
    CHECK(!WiFi.getAutoReconnect());
    wifi_manager_idle_link(false,lost+66000u);
    CHECK(WiFi.getAutoReconnect() && WiFi.reconnect_calls==retries+7);
    CHECK(wifi_creds_set_autoconnect(false,false));
    wifi_manager_idle_link(true,lost+105000u);
    CHECK(WiFi.reconnect_calls==retries+7 && !WiFi.getAutoReconnect());
    WiFi.mode(WIFI_OFF);
    CHECK(bluetooth_manager_set_powered(true));
    power_note_activity(1000000);
    power_tick(1060000);power_tick(1900000);
    CHECK(power_idle_allowed() && !power_is_asleep() && bluetooth_manager_powered());
    CHECK(power_idle_wait_ms(1900000)<=20);
    CHECK(power_idle_wait_ms(1900497)<=3);
    CHECK(!std::strcmp(motion_stats().profile,"Interrupt"));
    const auto ble_arms=motion_stats().arms;
    const auto bt=RadioKind::Bluetooth;
    CHECK(radio_power_status(bt).state==RadioPowerState::Reduced);
    CHECK(ble_stack_acquire());
    CHECK(!power_idle_allowed() && radio_power_status(bt).state==RadioPowerState::Performance);
    CHECK(!radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    ble_stack_release();
    CHECK(!radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(radio_power_status(bt).cooldown_ms==5000);
    lv_tick_inc(5000);
    CHECK(radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(radio_power_request(bt,RadioPowerAction::Restore,RadioPowerReason::Input));
    CHECK(radio_power_status(bt).state==RadioPowerState::Active);
    CHECK(!radio_power_request(bt,RadioPowerAction::Suspend,RadioPowerReason::Idle));
    // Only an opted-in shared GATT lease may request connection parameters.
    const uint16_t peer=1,other=2;
    CHECK(!ble_link_attach(peer));
    CHECK(ble_stack_acquire());
    CHECK(!ble_link_attach(peer));ble_host_sim_set_authenticated(peer);
    const auto link_token=ble_link_attach(peer);
    CHECK(link_token && !ble_link_attach(other));
    radio_power_ble_tick(false);
    CHECK(sim_link_request.minimum==36 && sim_link_request.maximum==48 && sim_link_request.timeout==500);
    ble_link_result(other,true,40,0);radio_power_ble_tick(false);
    CHECK(ble_link_stats().pending);
    ble_link_result(peer,true,40,0);radio_power_ble_tick(false);
    CHECK(ble_link_stats().applied==BleInterval::Normal);
    CHECK(ble_link_activity(link_token,BleTraffic::Idle));
    lv_tick_inc(5000);
    CHECK(radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    radio_power_ble_tick(true);
    CHECK(sim_link_request.minimum==120 && sim_link_request.maximum==240 && sim_link_request.latency==2);
    ble_link_result(peer,true,150,2);radio_power_ble_tick(true);
    CHECK(ble_link_stats().applied==BleInterval::Saving);
    CHECK(ble_link_activity(link_token,BleTraffic::Transfer));
    radio_power_ble_tick(true);
    CHECK(sim_link_request.minimum==12 && sim_link_request.maximum==24 && !sim_link_request.latency);
    ble_link_result(peer,true,20,0);radio_power_ble_tick(true);
    CHECK(ble_link_stats().applied==BleInterval::Performance && !power_idle_allowed());
    CHECK(ble_link_activity(link_token,BleTraffic::Routine));
    sim_link_error=1;radio_power_ble_tick(false);sim_link_error=0;
    CHECK(!ble_link_stats().pending && ble_link_stats().failures==1);
    ble_stack_release();radio_power_ble_tick(false);
    CHECK(!ble_link_active() && !ble_link_activity(link_token,BleTraffic::Transfer));
    CHECK(ble_stack_acquire());
    ble_host_sim_set_authenticated(other);
    const auto replacement=ble_link_attach(other);
    CHECK(replacement && replacement!=link_token);
    ble_link_detach(link_token);CHECK(ble_link_active());
    ble_link_detach(replacement);ble_stack_release();
    CHECK(!ble_link_active());
    CHECK(bluetooth_manager_set_powered(false));
    sim::hardware.mouse_connected=false;
    CHECK(mouse_hid_start() && bluetooth_manager_exclusive_active());
    radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle);lv_tick_inc(5000);
    CHECK(radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    mouse_hid_tick();mouse_hid_tick();mouse_hid_tick();
    CHECK(mouse_hid_slow_advertising() && !ble_stack_acquire());
    sim::hardware.mouse_connected=true;mouse_hid_tick();
    CHECK(!radio_power_request(bt,RadioPowerAction::Reduce,RadioPowerReason::Idle));
    CHECK(mouse_hid_is_connected() && !mouse_hid_slow_advertising());
    CHECK(radio_power_status(bt).connected && !power_idle_allowed());
    mouse_hid_stop();sim::hardware.mouse_connected=false;
    CHECK(!bluetooth_manager_powered());
    CHECK(gps_manager_acquire(GpsClient::Manual));
    power_tick(1900500);
    CHECK(!power_is_asleep() && gps_manager_powered());
    gps_manager_release(GpsClient::Manual);
    CHECK(usb_sd_start());power_tick(1901000);
    CHECK(power_mode()==PowerMode::Awake);
    CHECK(!power_idle_allowed() && !power_is_asleep());usb_sd_stop();
    // PM11: opt-in only. Even a powered receiver cannot sleep with pending work.
    meshtastic_set_announce(false,600000);
    meshtastic_set_telemetry(false);
    meshtastic_set_position_sharing(false,0);
    meshtastic_set_active(true);
    CHECK(meshtastic_is_active() && meshtastic_sleep_ready());
    power_tick(1901500);
    CHECK(!power_is_asleep() && (power_lifecycle_stats().blockers&BlockPeripheral));
    CHECK(settings_panel_set("save_lora_rx",1));
    meshtastic_set_telemetry(true,600000);
    power_tick(1902000);CHECK(!power_is_asleep());
    meshtastic_set_telemetry(false);
    const int packets=meshtastic_get_rx_count();
    radio.inject_packet(23);
    power_tick(1902500);CHECK(!power_is_asleep()&&meshtastic_rx_pending());
    meshtastic_bg_tick();CHECK(meshtastic_get_rx_count()==packets+1);
    power_tick(1903000);
    CHECK(power_is_asleep() && power_lifecycle_stats().lora_sleeps==1);
    // Model a latched DIO1 with the ordinary rising-edge ISR masked.
    radio.pending_packet=24;
    power_tick(1903001);
    CHECK(!power_is_asleep() && power_screen_off() && !power_screen_locked());
    CHECK(power_mode()==PowerMode::Saving && power_lifecycle_stats().last_wake==WakeReason::LoRa);
    CHECK(power_lifecycle_stats().lora_wakes==1 && meshtastic_rx_pending());
    CHECK(meshtastic_get_rx_count()==packets+1 && radio_control_nfc_saving());
    meshtastic_bg_tick();meshtastic_bg_tick();
    CHECK(meshtastic_get_rx_count()==packets+2 && meshtastic_sleep_ready());
    power_tick(1904000);CHECK(!power_is_asleep());
    power_tick(1908500);
    CHECK(power_mode()==PowerMode::Saving);
    CHECK(power_is_asleep() && power_lifecycle_stats().stage==PowerStage::LightSleep);
    CHECK(motion_stats().arms==ble_arms);
    const auto sleep_events=motion_stats().sleep_events;
    radio.inject_packet(25);
    motion_sim_event();power_tick(1908501);
    CHECK(meshtastic_rx_pending() && power_lifecycle_stats().lora_wakes==2);
    meshtastic_bg_tick();CHECK(meshtastic_get_rx_count()==packets+3);
    meshtastic_set_active(false);
    CHECK(settings_panel_set("save_lora_rx",0));
    CHECK(lv_screen_active()==sim::create_clock());
    CHECK(motion_stats().sleep_events==sleep_events+1 && !std::strcmp(motion_stats().profile,"Interrupt"));
    CHECK(!power_is_asleep() && !power_screen_off() && power_mode()==PowerMode::Saving);
    CHECK(power_lifecycle_stats().motion_glance && radio_control_nfc_saving());
    lightsleep();CHECK(!power_is_asleep());
    power_button_down(1908600);power_button_up(1908601);
    CHECK(!power_allow_click() && power_mode()==PowerMode::Awake && !radio_control_nfc_saving());
    CHECK(!std::strcmp(motion_stats().profile,"Normal 10 Hz"));
    lv_obj_clear_state(save,LV_STATE_CHECKED);
    lv_obj_send_event(save,LV_EVENT_VALUE_CHANGED,nullptr);
    CHECK(!power_save_enabled() && std::strstr(lv_label_get_text(hint),"Awake"));
    power_note_activity(100);
    power_tick(60100);
    power_tick(65100);
    power_tick(901100);
    CHECK(power_screen_off() && !power_is_asleep() && !power_idle_allowed());
    screenon();
    sim::show_home();
    screenlock();CHECK(power_screen_locked());screenunlock();CHECK(!power_screen_locked());
    screenoff();CHECK(power_screen_off());screenon();CHECK(!power_screen_off());
    power_note_activity(100);
    power_tick(60099);CHECK(!power_screen_off());
    power_tick(60100);CHECK(power_screen_off()&&!power_is_asleep());
    CHECK(power_back_button_down(60101));CHECK(!power_screen_off());
    power_back_button_up(60102);
    power_tick(120101);CHECK(!power_screen_off());
    power_tick(120102);CHECK(power_screen_off());
    screenon();
    power_set_screenoff_timeout(0,0);power_tick(4000000);CHECK(!power_screen_off());
    power_set_screenoff_timeout(300000,0xfffffff0u);
    power_tick(0xfffffff0u+299999u);CHECK(!power_screen_off());
    power_tick(0xfffffff0u+300000u);CHECK(power_screen_off());
    screenon();power_set_screenoff_timeout(60000,0);
    // A worker may finish and release its radio before the UI consumes its result.
    UiEvent completion;
    completion.kind=UiEventKind::Timezone;
    CHECK(event_publish(completion));
    lightsleep();CHECK(!power_is_asleep());
    CHECK(event_take(UiEventKind::Timezone,completion));
    event_back_from_isr();
    lightsleep();CHECK(!power_is_asleep() && event_take_back());
    lightsleep();CHECK(power_is_asleep()&&power_screen_off());
    CHECK(power_back_button_down(1));CHECK(!power_is_asleep()&&!power_screen_off()&&!power_screen_locked());
    power_back_button_up(2);
    power_button_down(10);power_tick(3009);CHECK(!power_screen_off());
    power_button_up(3009);power_tick(3009);CHECK(!power_is_asleep());CHECK(power_allow_click());
    WiFi.mode(WIFI_STA);
    CHECK(gps_manager_acquire(GpsClient::Manual));
    power_button_down(6000);power_tick(9000);
    CHECK(power_screen_locked()&&!power_screen_off()&&!power_is_asleep());
    CHECK(sim::hardware.watch.display_on());
    power_button_up(9100);power_tick(9899);CHECK(!power_is_asleep());
    power_tick(9900);CHECK(power_is_asleep() && !sim::hardware.watch.display_on());
    CHECK(power_mode()==PowerMode::DeepSleep);
    CHECK(!gps_manager_powered() && WiFi.getMode()==WIFI_OFF);
    CHECK(!power_motion_wake(15000) && power_is_asleep());
    power_tick(20000);CHECK(power_is_asleep());
    power_button_down(20100);power_button_up(20101);CHECK(power_is_asleep());CHECK(!power_allow_click());
    power_tick(26000);CHECK(power_is_asleep());
    CHECK(power_back_button_down(27000));power_tick(29999);CHECK(power_is_asleep());
    power_tick(30000);CHECK(!power_is_asleep()&&!power_screen_off()&&!power_screen_locked());
    power_back_button_up(30100);
    CHECK(sim::hardware.watch.display_on());
    lv_tick_inc(1501);sim::tick_boot();CHECK(lv_screen_active()==sim::create_clock());
    power_button_down(33000);power_cancel_press();power_tick(39000);CHECK(!power_screen_locked());
    // A timer wins over a later alarm. Stopwatch time advances through sleep.
    power_set_autolock_timeout(0,millis());
    status_cache_sample_clock();
    struct tm local{};clock_screen_get_local_time(&local);
    alarm_set((local.tm_hour+1)%24,local.tm_min,true);
    CHECK(stopwatch_panel_action("start"));
    CHECK(timer_panel_action("start",5));
    screenoff();lightsleep();
    CHECK(power_is_asleep() && power_lifecycle_stats().next.reason==WakeReason::Timer);
    lv_tick_inc(4999);power_tick(millis());CHECK(power_is_asleep());
    lv_tick_inc(1);power_tick(millis());
    CHECK(!power_is_asleep() && !power_screen_off() && timer_expired());
    CHECK(power_lifecycle_stats().last_wake==WakeReason::Timer);
    CHECK(stopwatch_panel_state().elapsed_ms>=5000);
    CHECK(stopwatch_panel_action("reset") && timer_panel_action("reset"));
    alarm_snooze(1);
    screenoff();lightsleep();CHECK(power_is_asleep());
    lv_tick_inc(60000);power_tick(millis());
    CHECK(alarm_is_ringing() && !power_screen_off());
    CHECK(power_lifecycle_stats().last_wake==WakeReason::Snooze);
    screenoff();lightsleep();
    CHECK(!power_is_asleep() && (power_lifecycle_stats().last_idle_blockers&BlockDeadline));
    alarm_dismiss();screenon();alarm_set(7,0,false);
    sim::show_home();
    auto token=audio_acquire(AudioClient::Recorder);CHECK(token);
    CHECK(storage_local_acquire());
    power_button_down(40000);power_button_up(45000);power_tick(45000);power_tick(45900);
    CHECK(!power_is_asleep() && power_lifecycle_stats().stage==PowerStage::Stopping);
    CHECK(power_lifecycle_stats().blockers&BlockAudio);
    CHECK(!audio_acquire(AudioClient::Chime));
    audio_release(AudioClient::Recorder,token);
    power_tick(45910);CHECK(!power_is_asleep() && power_lifecycle_stats().stage==PowerStage::Draining);
    CHECK(!storage_local_acquire());
    storage_local_release();power_tick(45920);CHECK(power_is_asleep());
    CHECK(power_lifecycle_stats().last_shutdown_blockers&(BlockAudio|BlockStorage));
    // Wake and exercise the Settings software reboot actions.
    CHECK(power_back_button_down(46000));power_tick(51000);power_back_button_up(51001);
    lv_tick_inc(1501);sim::tick_boot();
    settings_screen_show();
    auto* sleep_button=find_action(lv_screen_active(),"Deep Sleep");CHECK(sleep_button);
    auto* restart=find_action(lv_screen_active(),"Restart Watch");CHECK(restart);
    lv_obj_send_event(restart,LV_EVENT_CLICKED,nullptr);
    lv_obj_send_event(sleep_button,LV_EVENT_CLICKED,nullptr);
    CHECK(!power_shutting_down());
    CHECK(!std::strcmp(lv_label_get_text(lv_obj_get_child(restart,0)),"Restart"));
    CHECK(!std::strcmp(lv_label_get_text(lv_obj_get_child(sleep_button,0)),"Confirm"));
    lv_obj_send_event(sleep_button,LV_EVENT_CLICKED,nullptr);
    CHECK(power_shutting_down() && !power_is_asleep());
    const auto layers=lv_obj_get_child_count(lv_layer_sys());
    power_tick(millis());
    CHECK(power_screen_locked() && !power_screen_off() && !power_is_asleep());
    CHECK(lv_obj_get_child_count(lv_layer_sys())==layers+1);
    auto* notice=lv_obj_get_child(lv_obj_get_child(lv_layer_sys(),-1),0);
    CHECK(!std::strcmp(lv_label_get_text(notice),"Entering deep sleep..."));
    lv_tick_inc(900);power_tick(millis());
    CHECK(lv_obj_get_child_count(lv_layer_sys())==layers);
    CHECK(power_is_asleep() && power_screen_off() && power_lifecycle_stats().stage==PowerStage::DeepSleep);
    CHECK(!power_motion_wake(millis()));
    power_button_down(millis());
    lv_tick_inc(2999);power_tick(millis());CHECK(power_is_asleep());
    lv_tick_inc(1);power_tick(millis());CHECK(!power_is_asleep());
    power_button_up(millis());
    lv_tick_inc(1501);sim::tick_boot();
    settings_screen_show();
    restart=find_action(lv_screen_active(),"Restart Watch");CHECK(restart);
    auto* launch=find_action(lv_screen_active(),"Backup & Restore");CHECK(launch);
    lv_obj_update_layout(lv_screen_active());
    CHECK(lv_obj_get_width(launch)>=130 && lv_obj_get_height(launch)>=48);
    CHECK(lv_obj_get_width(restart)>=130 && lv_obj_get_height(restart)>=48);
    lv_obj_send_event(restart,LV_EVENT_CLICKED,nullptr);CHECK(!power_shutting_down());
    lv_obj_send_event(restart,LV_EVENT_CLICKED,nullptr);CHECK(power_shutting_down());
    power_tick(lv_tick_get());CHECK(!power_is_asleep()&&!power_shutting_down());
    lv_tick_inc(1501);sim::tick_boot();
    settings_screen_show();
    auto* boot=find_action(lv_screen_active(),"USB Bootloader");CHECK(boot);
    lv_obj_update_layout(lv_screen_active());
    CHECK(lv_obj_get_width(boot)>=130 && lv_obj_get_height(boot)>=48);
    // A busy SD handle must prevent ROM entry, but cannot trap the watch
    // indefinitely on the bootloader request.
    CHECK(storage_local_acquire());
    lv_obj_send_event(boot,LV_EVENT_CLICKED,nullptr);CHECK(!sim_bootloader_requested);
    lv_obj_send_event(boot,LV_EVENT_CLICKED,nullptr);
    power_tick(lv_tick_get());
    CHECK(!sim_bootloader_requested && power_shutting_down() && !power_screen_off());
    CHECK(sim::hardware.watch.display_on() && sim::hardware.watch.brightness()>0);
    CHECK(!std::strcmp(lv_label_get_text(lv_obj_get_child(boot,0)),"Waiting"));
    CHECK(power_lifecycle_stats().blockers&BlockStorage);
    lv_tick_inc(POWER_BOOTLOADER_DRAIN_TIMEOUT_MS+1);power_tick(lv_tick_get());
    CHECK(!sim_bootloader_requested && !power_shutting_down() && !power_screen_locked());
    CHECK(power_lifecycle_stats().last_shutdown_blockers&BlockStorage);
    CHECK(!std::strcmp(lv_label_get_text(lv_obj_get_child(boot,0)),"Blocked"));
    storage_local_release();
    // Once resources are available the same confirmed button works again.
    lv_obj_send_event(boot,LV_EVENT_CLICKED,nullptr);CHECK(!sim_bootloader_requested);
    lv_obj_send_event(boot,LV_EVENT_CLICKED,nullptr);
    power_tick(lv_tick_get());CHECK(sim_bootloader_requested);
    CHECK(sim_bootloader_display_blank);
    CHECK(sim::hardware.watch.display_on() && sim::hardware.watch.brightness()>0);
    lv_tick_inc(1501);sim::tick_boot();
    // Retentive light sleep does not prevent the independent PIN deadline.
    const auto base=millis();
    power_set_screenoff_timeout(60000,base);
    power_set_autolock_timeout(300000,base);
    lv_tick_inc(60000);power_tick(millis());CHECK(power_screen_off());
    lv_tick_inc(5000);power_tick(millis());CHECK(!power_is_asleep());
    lightsleep();CHECK(power_is_asleep());
    lv_tick_inc(234999);power_tick(millis());CHECK(!pin_lock_active());
    lv_tick_inc(1);power_tick(millis());CHECK(pin_lock_active());
    CHECK(power_screen_off() && !power_is_asleep() && power_lifecycle_stats().last_wake==WakeReason::Pin);
    CHECK(power_back_button_down(millis()+1));power_back_button_up(millis()+2);
    CHECK(!power_is_asleep()&&!power_screen_off()&&pin_lock_unlock_screen_active());
    // Charging-only, including a full battery, permits retentive sleep.
    // Idle blockers are recorded only with the display blank, as in the
    // actual Smart Power admission path, not on the PIN entry screen.
    screenoff();CHECK(power_screen_off());
    sim::hardware.watch.set_usb_power(true);
    sim::hardware.watch.set_charging(true);
    power_usb_connection_changed(true);
    lightsleep();CHECK(!power_is_asleep()&&(power_lifecycle_stats().blockers&BlockUsbHost));
    lv_tick_inc(UsbSleepGuard::enumeration_ms);
    // An enumerated PC (CDC without SD export) still vetoes sleep.
    sim::hardware.watch.set_usb_host(true);
    lightsleep();CHECK(!power_is_asleep()&&(power_lifecycle_stats().blockers&BlockUsbHost));
    sim::hardware.watch.set_usb_host(false);
    CHECK(usb_sd_start());
    lightsleep();CHECK(!power_is_asleep()&&(power_lifecycle_stats().blockers&BlockUsb));
    usb_sd_stop();
    lightsleep();CHECK(power_is_asleep()&&power_screen_off());
    // Charge completion leaves VBUS present; unplug is a silent wake.
    sim::hardware.watch.set_charging(false);
    sim::hardware.watch.set_battery(100);
    power_tick(millis());CHECK(power_is_asleep());
    sim::hardware.watch.set_usb_power(false);
    power_tick(millis());CHECK(!power_is_asleep()&&power_screen_off());
    lightsleep();CHECK(power_is_asleep());
    sim::hardware.watch.set_usb_power(true);
    power_tick(millis());CHECK(!power_is_asleep()&&power_screen_off());
    lightsleep();CHECK(!power_is_asleep()&&(power_lifecycle_stats().blockers&BlockUsbHost));
    lv_tick_inc(UsbSleepGuard::enumeration_ms);
    lightsleep();CHECK(power_is_asleep()&&power_screen_off()); // full battery, still plugged in
    return 0;
}
