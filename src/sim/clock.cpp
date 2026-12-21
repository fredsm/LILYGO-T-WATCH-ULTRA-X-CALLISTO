#include "../pager_screen.h"
#include "../ui_scheduler.h"
#include "../power_manager.h"
#include "../battery_leaf.h"
#include "../mouse_screen.h"
#include "../mouse_hid.h"
#include "../shortcut_registry.h"
#include "../alarm_screen.h"
#include "../calendar_screen.h"
#include "radio_control.h"
#include "../config_backup.h"
#include "../webpanel.h"
#include "../panel_screen_share.h"
#include "../subghz_manager.h"
#include "../usb_sd_screen.h"
#include "../edge_navigation.h"
#include "../quick_controls_screen.h"
#include "../layout_manager_screen.h"
#include "../settings_screen.h"
#include "../onboarding.h"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include "clock.hpp"
#include "navigation.hpp"
#include "../layout_config.h"
#include "../watch_display_geometry.h"
#include "screens.hpp"
// Original firmware accesses the colon span's style directly. LVGL 9 keeps
// that struct definition in this header; the simulator pins the same version.
#include <src/widgets/span/lv_span_private.h>
#include "mock/LilyGoLib.h"
#include "mock/esp_wifi.h"
#include "mock/esp_bt.h"
#include "../pager.h"
#include "../usb_sd.h"
#include "../tech_art.h"
#include "../nfc_icon.h"
#include "../weather.h"
#include "../alarm.h"
#include "../stopwatch_screen.h"
#include "../timer_screen.h"
#include "../wardriver_screen.h"
#include "../meshtastic_screen.h"
#include "../meshtastic.h"
#include "../tools_screen.h"
#include "../time_screen.h"
#include "../pin_lock_screen.h"
#include "../diagnostics_screen.h"
#include "../task_manager.h"
#include "../gps_navigation_screen.h"
#include "../status_cache.h"
#include "../timezone.h"
#include "../i2c_bus_manager.h"
#include "../storage_manager.h"
#include "../crash_history.h"
#include "../startup_trace.h"
#include "../fault_recovery.h"
#include "../map_tile_loader.h"
#include "../mic_rec.h"
#include "../portscan.h"
#include "../tool_policy.h"
#include "../evil_twin_screen.h"
#include "../encryption_screen.h"
#include "../vault_screen.h"
#include "../idwallet_screen.h"
#include <ctime>
#include <cstdio>

// Host-only weather fixture. Never starts HTTP, Wi-Fi or a worker task.
namespace { bool weather_valid=false; uint32_t weather_at=0; }
bool weather_fetch_async(){weather_valid=true;weather_at=lv_tick_get();return true;}
bool weather_is_fetching(){return false;}
WeatherSample weather_get(){
    WeatherSample w;w.valid=weather_valid;w.temp_c=22.0f;w.humidity_pct=55;w.pressure_hpa=1013;
    w.age_ms=lv_tick_get()-weather_at;w.age_known=weather_valid;w.forecast_valid=weather_valid;w.today_index=0;
    for(auto& d:w.days){d.high_c=27;d.low_c=15;}
    w.days[0].precip_pct=20;
    w.days[1].rain_mm=5;w.days[1].precip_pct=85;w.days[1].code=63;return w;
}
const char* weather_last_status_text(){return weather_valid?"OK":"Tap to refresh";}
const char* weather_gps_status_text(){return "";}
void clock_screen_show();

#include "original_clock.inc"

void clock_screen_get_local_time(struct tm* out){status_cache_clock(out);timezone_localize(out);}
void clock_screen_refresh(){if(clock_screen)update_clock();}

namespace sim {
// Use the firmware renderers against host-only device state.
void refresh_status_icons(){
    update_lora_indicator();update_bt_indicator();update_wifi_indicator();
    update_sd_indicator();update_nfc_indicator();update_wardriver_indicator();
    const bool gps_on=gps_screen_is_powered();
    clock_screen_set_gps_active(gps_on);
    if(gps_on)clock_screen_set_sat_count(instance.gps.satellites.isValid()
        ? instance.gps.satellites.value() : 0);
}
void home_gesture(lv_event_t* e){on_clock_gesture(e);}
void power_button_click(){
    panel_screen_physical_input();
    edge_navigation_cancel();
    if(pin_lock_active()||quick_controls_dismiss())return;
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_handle_back())return;
#endif
    if(onboarding_screen_is_active()||recent_tools_back()||tools_manager_back()||tool_shortcuts_editor_back()||layout_manager_screen_back())return;
    navigation_forward_step();
}
void back_button_click(){
    panel_screen_physical_input();
    edge_navigation_cancel();
    static bool seen=false;static uint32_t last=0;
    const auto now=lv_tick_get();if(seen && now-last<250)return;
    seen=true;last=now;if(pin_lock_handle_back())return;
    navigation_back_step();
}
void back_button_hold(){
    panel_screen_physical_input();
    edge_navigation_cancel();
    if(pin_lock_handle_back())return;
    navigation_return_home();
}
lv_obj_t* create_clock(){
    if(!clock_screen){
        create_original_clock();
        lv_obj_add_event_cb(clock_screen,home_gesture,LV_EVENT_GESTURE,nullptr);
        lv_obj_update_layout(clock_screen);
        realign_status_icons();
        update_clock();
        update_battery();
        layout_battery_indicators();
        refresh_status_icons();
    }
    return clock_screen;
}
void install_edge_navigation(){edge_navigation_install(clock_screen,navigation_edge_action);}
void refresh_clock(){
    if(!clock_screen)return;
    if(lv_tick_get()-last_update_ms>=BackgroundPolicy::statusMs){
        last_update_ms=lv_tick_get();
        static BackgroundInterval battery;
        const auto policy=BackgroundPolicy::select(power_mode()==PowerMode::Saving,
                                                    power_options().polling,false);
        status_cache_poll_clock();
        if(battery.take(lv_tick_get(),policy.batteryMs()))power_sample_battery();
        if(power_screen_off() || lv_screen_active()!=clock_screen)return;
        update_clock();update_battery();layout_battery_indicators();
        refresh_status_icons();
    }
}
}

// Remote controls follow firmware navigation without invoking the physical
// input path (which deliberately invalidates sharing and applies cooldown).
void panel_screen_button(char button){
    edge_navigation_cancel();
    if(button=='h')navigation_return_home();
    else if(button=='b')navigation_back_step();
    else if(button=='p'){
        if(quick_controls_dismiss())return;
#ifdef TWATCH_ADDON_SDK
        if(addon_sdk_handle_back())return;
#endif
        if(onboarding_screen_is_active()||recent_tools_back()||tools_manager_back()||tool_shortcuts_editor_back()||layout_manager_screen_back())return;
        navigation_forward_step();
    }
}
