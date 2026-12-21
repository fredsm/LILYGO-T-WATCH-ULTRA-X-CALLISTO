#include "../mouse_hid.h"
#include "../shortcut_registry.h"
#include "../network_access.h"
#include <cstring>
#include "../threat_radar.h"
#include "../assist_manager.h"
#include "../audio_manager.h"
#include "../gps_navigation_screen.h"
#include "../power_manager.h"
#include "../ui_scheduler.h"
#include "../usb_sd.h"
#include "../api_tools_screen.h"
#include "../subghz_radio_screen.h"
#include "../lora_radio_screen.h"
#include "../edge_navigation.h"
#ifdef TWATCH_ADDON_SDK
#include "platform_hooks.h"
#endif
#include "../layout_remote.h"
#include "../settings_screen.h"
#include "../date_time_screen.h"
#include "../timezone.h"
#include "../layout_manager_screen.h"
#include "../camera_screen.h"
#include "../gatt_explorer_screen.h"
#include "../map_screen.h"
#include "../nfc_screen.h"
#include "../nfc_diagnostics_screen.h"
#include "../nfc_emulator_screen.h"
#include "../nfc_saved_screen.h"
#include "../nfc_write_screen.h"
#include "../nfc_memory_screen.h"
#include "../voice_screen.h"
#include "../wardriver_screen.h"
#include "../arp_mitm_screen.h"
#include "../badusb_screen.h"
#include "../deauther_screen.h"
#include "../wpa3_sae_screen.h"
#include "../evil_twin_screen.h"
#include "../drone_screen.h"
#include "../rid_spoof_screen.h"
#include "../mifare_screen.h"
#include "../scan_screen.h"
#include "../scan_engine.h"
#include "../wifi_manager.h"
#include "../radio_control.h"
#include "../subghz_manager.h"
#include "../scan_radio.h"
#include "screens.hpp"
#include "clock.hpp"
#include "navigation.hpp"
#include "../layout_config.h"
#include "startup.hpp"
#include "../pin_lock_screen.h"
#include "../tools_screen.h"
#include "../tool_policy.h"
#include "../task_manager.h"
#include "../api_client.h"
#include "../webpanel.h"
#include "../diagnostics_manager.h"
#include "../event_manager.h"
#include "../diagnostics_screen.h"
#include <ctime>
#include "../stopwatch_screen.h"
#include "../calendar_screen.h"
#include "../timer_screen.h"
#include "../alarm_screen.h"
#include "../time_screen.h"
#include "../usb_sd_screen.h"
#include "../sd_manager_screen.h"
#include "../encryption_screen.h"
#include "../vault_screen.h"
#include "../idwallet_screen.h"
#include "../vault_manager.h"
#include "../storage_manager.h"
#include "../record_mirror.h"
#include "../idwallet.h"
#include "mock/hardware.hpp"
#include "../mouse_screen.h"
#include "../webpanel_screen.h"
#include "../pager_screen.h"
#include "../adsb_screen.h"
#include "../mic_screen.h"
#include "../gps_screen.h"
#include "../car_screen.h"
#include "../nodes_screen.h"
#include "../configuration_screen.h"
#include "../send_message_screen.h"
#include "../channels_screen.h"
#include "../meshtastic_screen.h"
#include "../meshtastic.h"
#include "../radio_manager.h"
#include "../espnow_screen.h"
#include "../lora_screen.h"
#include "../wifi_radio_screen.h"
#include "../calmati_remote_screen.h"
#include "../calmati_targets_screen.h"
#include "../calmati_result_screen.h"
#include "../settings_screen.h"
#include "../wifi_screen.h"
#include "../wifi_audit_screen.h"
#include "../wifi_arp_screen.h"
#include "../wifi_lan_screen.h"
#include "../wifi_diagnostics_screen.h"
#include "../bluetooth_screen.h"
#include "../analyze_screen.h"
#include "../radio_analyze_screen.h"
#include "../bt_analyze_screen.h"
#include "../band_scanner_screen.h"
#include "../portscan_screen.h"
#include "../ble_pair_screen.h"
#include "../ble_signature_screen.h"
#include "../ble_spoof_screen.h"
#include "../waterfall_screen.h"
#include "../threat_radar_screen.h"

namespace {
lv_obj_t* home_screen=nullptr;
lv_obj_t* voice_screen=nullptr;
void show_voice(){voice_screen_show();voice_screen=lv_screen_active();}
bool voice_active(){return voice_screen && lv_screen_active()==voice_screen;}
void show_results(){calmati_result_screen_show("SIM RESULTS","/demo",false);}
void show_ports(){portscan_screen_show(0xc000020a,"SIM host");}
lv_obj_t* task_screen=nullptr;
void show_task(){task_manager_show();task_screen=lv_screen_active();}
bool task_active(){return task_screen && lv_screen_active()==task_screen;}
// Match the independent lazy tool screens in firmware setup. Keep the
// registry create functions available for explicit screen tests.
bool lazy_boot(const char* name){
    static const char* const names[]={"map","espnow","threat_radar","adsb","mic","webpanel","usb_sd","sd_manager","encryption","idwallet","wifi_audit","wifi_arp","wifi_lan","wifi_diagnostics","radio_analyze","nfc_memory","pager","mouse","portscan","calendar","time","channels","nodes","camera","analyze","bt_analyze","band_scanner","waterfall","nfc_write","mifare","wpa3_sae"};
    for(const auto* n:names)if(!strcmp(n,name))return true;
    return false;
}
const sim::Screen registry[]={
#define SIM_SCREEN(name,create,show,active,stop) {#name,create,show,active,stop},
#include "screens.inc"
#undef SIM_SCREEN
 {"task_manager",nullptr,show_task,task_active,nullptr},
 {"diagnostics",nullptr,diagnostics_screen_show,diagnostics_screen_is_active,nullptr},
 {"memory_details",nullptr,memory_details_screen_show,memory_details_screen_is_active,nullptr},
 {"quick_controls",nullptr,sim::show_quick_controls,sim::quick_controls_active,nullptr},
};
}
namespace sim {
void initialize_filesystem();
const Screen* screens(std::size_t& count){count=sizeof(registry)/sizeof(registry[0]);return registry;}
void initialize_screens(lv_obj_t* home){event_manager_init();ui_task_claim();create_clock();home_screen=home;initialize_filesystem();storage_init(sim::hardware.sd_ready);vault::init();idwallet::init_storage();record_mirror::bind_images();network_access_load();radio_control_load();sx1262_power_boot_off();storage_bind_lvgl();tool_policy_load();layout_load();layout_remote_load();for(const auto& s:registry)if(s.create&&!lazy_boot(s.name))s.create();timezone_init();timezone_load_on_boot();initialize_navigation();lv_screen_load(home);install_edge_navigation();diagnostics_init();diagnostics_set_home(home);radio_control_begin();}
void tick(){
    if(!power_is_asleep() && radio_mode_allows(RadioKind::LoRa) && meshtastic_rx_pending()){
        meshtastic_rx_woke();
        meshtastic_bg_tick();
    }
    record_mirror::tick();
    if(!power_screen_off()&&!power_motion_glance())tools_artwork_tick();
    webpanel_tick();
    static BackgroundMaintenance maintenance;
    const auto policy=BackgroundPolicy::select(power_mode()==PowerMode::Saving,
        power_options().polling, webpanel_is_running() || usb_sd_is_running() ||
        (!power_screen_off() && lv_display_get_inactive_time(lv_display_get_default())<500));
    const bool grouping=policy.profile==BackgroundProfile::Saving;
    const bool check_schedule=maintenance.begin(millis(),grouping);
    const bool grouped=grouping && check_schedule;
    api_client_tick(check_schedule);
    diagnostics_scheduler_profile(policy.profile,grouped);
    if(maintenance.syncDue(millis(),policy,grouped,timezone_bg_urgent()))timezone_bg_tick();
    assist_manager_tick();audio_service();wifi_manager_tick();radio_control_tick();mouse_hid_tick();gps_track_reminder_tick();
    scan_radio_tick();scan_engine_tick();edge_navigation_tick();layout_manager_screen_tick();refresh_clock();
    if(nfc_screen_worker_ready())nfc_screen_worker();
    if(nfc_write_screen_worker_ready())nfc_write_screen_worker();
    if(nfc_memory_screen_worker_ready())nfc_memory_screen_worker();
    if(mifare_screen_worker_ready())mifare_screen_worker();
    wardriver_bg_tick();
    if(threatradar_bg_tick_ready())threatradar_bg_tick();
    if(!power_screen_off() && wardriver_screen_is_active())wardriver_screen_update();
    if(!sim::startup_active())pin_lock_enforce();
#ifdef TWATCH_ADDON_SDK
    addon_sdk_ui_tick();
#endif
}
void leave_screen(){for(const auto& s:registry)if(s.active()&&s.stop)s.stop();}
void show_home(){
    layout_stack_reset();tool_launch_clear();
    // On motion wake, let the logger's unload handler preserve recording.
    if(!(power_screen_off() && power_save_enabled() && gps_navigation_screen_is_active()))
        leave_screen();
    lv_screen_load(home_screen);
}
}
void clock_screen_show(){sim::show_home();}

