#include "nfc_diagnostics_screen.h"
#include "nfc_manager.h"
#include "radio_power.h"
#include "radio_control.h"
#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "memory_manager.h"
#include "secure_storage.h"
#include <lvgl.h>
#include <Arduino.h>
#include <cstdio>

namespace {
lv_obj_t *screen=nullptr,*details=nullptr,*trial_label=nullptr;
NfcDetectionId trial=0;
bool trial_active(){auto s=nfc_detection_state(trial);return s!=NfcDetectionState::Invalid&&s!=NfcDetectionState::Failed&&s!=NfcDetectionState::Expired;}
void refresh(){
    // A diagnostic does not copy or retain a card identity or NDEF payload.
    const auto trial_state=nfc_detection_state(trial);
    if(trial_state==NfcDetectionState::Result)nfc_detection_ack(trial);
    auto ds=nfc_detection_stats();
    if(trial_label)lv_label_set_text(trial_label,trial_active()?"Stop trial":"60s trial");
    auto state=radio_power_status(RadioKind::Nfc);
    auto stats=nfc_reader_stats();
    auto health=nfc_health_stats();auto mem=tw_memory::stats(MemoryOwner::NFC);
    char text[1800];
    int n=snprintf(text,sizeof(text),
        "Controller: ST25R3916\nMode: %s\nPower: %s\nConsumer: %s\nProfile: %s\nLease remaining: %lu ms\n\n"
        "Last initialization: %s\nAttempts: %lu | Failed: %lu\nDiscovery errors: %lu\nSmart Power cancellations: %lu\n\n"
        "Discovery: A / B / F / V\nNDEF: driver-dependent\nWrite: A/B/F/V NDEF (driver-dependent)\nFormat: blank Type 2 only\nMemory: Type 2 / standard Type 5 (read-only)\n"
        "Emulation: deferred (driver)\nLow-power detect: experimental (awake only)\nTrial: %s\nArms / IRQ / hits: %lu / %lu / %lu\nFalse / duplicate / errors: %lu / %lu / %lu\nStart with no tag; Refresh acknowledges a hit.\n\nReader detections A/B/F/V: %lu/%lu/%lu/%lu\n"
        "Reader totals: %lu OK | %lu unsupported | %lu errors | %lu timeout | %lu cancelled\n\n"
        "NFC PSRAM: %lu B (peak %lu B)\nAllocation failures: %lu\n\n"
        "Profiles: %s\nBefore: %s\nAfter: %s\n\n"
        "Operations (this boot)\nLast / max elapsed time includes tag wait and confirmation.\n",
        radio_mode_name(state.mode),radio_power_state(state.state),state.consumer,
        nfc_power_profile_name(nfc_manager_power_profile()),(unsigned long)nfc_manager_remaining_ms(nfc_reader_owner(),millis()),
        health.health==NfcHealth::Untested?"Not observed":health.health==NfcHealth::Ready?"Succeeded":"Failed",
        (unsigned long)health.init_attempts,(unsigned long)health.init_failures,(unsigned long)health.discovery_errors,(unsigned long)health.smart_cancels,
        nfc_detection_state_name(trial_state),(unsigned long)ds.arms,(unsigned long)ds.irqs,(unsigned long)ds.reads,
        (unsigned long)ds.false_triggers,(unsigned long)ds.duplicates,(unsigned long)ds.failures,
        (unsigned long)health.discovered[0],(unsigned long)health.discovered[1],(unsigned long)health.discovered[2],(unsigned long)health.discovered[3],
        (unsigned long)stats.completed,(unsigned long)stats.unsupported,(unsigned long)stats.errors,
        (unsigned long)stats.timeouts,(unsigned long)stats.cancelled,
        (unsigned long)mem.bytes,(unsigned long)mem.peak,(unsigned long)mem.failures,
        secure_storage::policy_status(secure_storage::Dataset::NfcProfiles),
        secure_storage::policy_status(secure_storage::Dataset::NfcBefore),
        secure_storage::policy_status(secure_storage::Dataset::NfcAfter));
    constexpr const char* names[]={"Card Info","Read NDEF","Memory","Write NDEF","Format"};
    static_assert(sizeof(names)/sizeof(*names)==unsigned(NfcOperation::Count),"NFC operation labels");
    for(unsigned i=0;i<unsigned(NfcOperation::Count)&&n>=0&&size_t(n)<sizeof(text);++i){
        const auto& s=health.operations[i];
        n+=snprintf(text+n,sizeof(text)-n,"\n%s: %lu OK / %lu failed\n%lu cancelled / %lu timeout\nLast %lu ms | Max %lu ms\n",names[i],
            (unsigned long)s.ok,(unsigned long)s.failed,(unsigned long)s.cancelled,(unsigned long)s.timed_out,(unsigned long)s.last_ms,(unsigned long)s.max_ms);
    }
    lv_label_set_text(details,text);
}
void create(){
    screen=owned_screen_create("tool:nfc/diagnostics","nfc diagnostics");
    lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    auto* title=lv_label_create(screen);lv_label_set_text(title,"NFC Diagnostics");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,20);
    auto* panel=lv_obj_create(screen);lv_obj_set_size(panel,350,350);lv_obj_align(panel,LV_ALIGN_TOP_MID,0,62);
    lv_obj_set_scroll_dir(panel,LV_DIR_VER);
    details=lv_label_create(panel);lv_obj_set_width(details,lv_pct(100));lv_label_set_long_mode(details,LV_LABEL_LONG_WRAP);
    auto* button=lv_button_create(screen);lv_obj_set_size(button,160,48);lv_obj_align(button,LV_ALIGN_BOTTOM_MID,-88,-24);
    auto* label=lv_label_create(button);lv_label_set_text(label,"Refresh");lv_obj_center(label);
    lv_obj_add_event_cb(button,[](lv_event_t*){refresh();},LV_EVENT_CLICKED,nullptr);
    auto* detect=lv_button_create(screen);lv_obj_set_size(detect,160,48);lv_obj_align(detect,LV_ALIGN_BOTTOM_MID,88,-24);
    trial_label=lv_label_create(detect);lv_label_set_text(trial_label,"60s trial");lv_obj_center(trial_label);
    lv_obj_add_event_cb(detect,[](lv_event_t*){
        if(!tool_policy_enabled("tool:nfc/diagnostics"))return;
        if(trial_active())nfc_detection_cancel(trial);
        else trial=nfc_detection_subscribe(NfcReadMode::CardInfo,NFC_DETECTION_MAX_MS,true);
        refresh();
        if(!trial)lv_label_set_text(details,"Trial unavailable: unlock watch, enable NFC/Reader, and end other NFC work. Hardware detection is experimental.");
    },LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(screen,[](lv_event_t*){nfc_diagnostics_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
}
}
void nfc_diagnostics_screen_show(){
    if(!tool_policy_enabled("tool:nfc/diagnostics"))return;
    if(!screen)create();
    refresh();lv_screen_load(screen);
}
void nfc_diagnostics_screen_stop(){if(trial)nfc_detection_cancel(trial);trial=0;}
bool nfc_diagnostics_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool nfc_diagnostics_screen_back(){
    if(!nfc_diagnostics_screen_is_active())return false;
    if(!tool_folder_return("NFC"))tools_screen_show();
    return true;
}
