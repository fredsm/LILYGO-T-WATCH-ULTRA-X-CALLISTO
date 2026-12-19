#include "nfc_diagnostics_screen.h"
#include "nfc_manager.h"
#include "radio_power.h"
#include "radio_control.h"
#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include <lvgl.h>
#include <cstdio>

namespace {
lv_obj_t *screen=nullptr,*details=nullptr;
void refresh(){
    auto state=radio_power_status(RadioKind::Nfc);
    auto stats=nfc_reader_stats();
    char text[640];
    snprintf(text,sizeof(text),
        "Controller: ST25R3916\nMode: %s\nPower: %s\nConsumer: %s\n\n"
        "Discovery: A / B / F / V\nNDEF: driver-dependent\nWrite: A/B/F/V NDEF (driver-dependent)\nFormat: blank Type 2 only\nMemory: Type 2 / standard Type 5 (read-only)\n"
        "Emulation: deferred (driver)\n\nReader requests (this boot)\n"
        "Completed: %lu\nUnsupported: %lu\nErrors: %lu\nTimeouts: %lu\nCancelled: %lu",
        radio_mode_name(state.mode),radio_power_state(state.state),state.consumer,
        (unsigned long)stats.completed,(unsigned long)stats.unsupported,(unsigned long)stats.errors,
        (unsigned long)stats.timeouts,(unsigned long)stats.cancelled);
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
    auto* button=lv_button_create(screen);lv_obj_set_size(button,180,48);lv_obj_align(button,LV_ALIGN_BOTTOM_MID,0,-24);
    auto* label=lv_label_create(button);lv_label_set_text(label,"Refresh");lv_obj_center(label);
    lv_obj_add_event_cb(button,[](lv_event_t*){refresh();},LV_EVENT_CLICKED,nullptr);
}
}
void nfc_diagnostics_screen_show(){
    if(!tool_policy_enabled("tool:nfc/diagnostics"))return;
    if(!screen)create();
    refresh();lv_screen_load(screen);
}
bool nfc_diagnostics_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool nfc_diagnostics_screen_back(){
    if(!nfc_diagnostics_screen_is_active())return false;
    if(!tool_folder_return("NFC"))tools_screen_show();
    return true;
}
