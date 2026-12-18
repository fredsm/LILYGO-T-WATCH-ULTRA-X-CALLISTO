#include "diagnostic_log.h"
#include "screen_owner.h"
#include "crash_history.h"
#include "shortcut_registry.h"
#include "gps_tool_icons.h"
#include "layout_config.h"
#include "tool_policy.h"
#include "bluetooth_screen.h"
#include "meshtastic_screen.h"
#include "calmati_remote_screen.h"
#include "adsb_screen.h"
#include "gps_screen.h"
#include "car_screen.h"
#include "map_screen.h"
#include "map_saved_places_screen.h"
#include "gps_navigation_screen.h"
#include "nfc_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_saved_screen.h"
#include "mifare_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "rid_spoof_screen.h"
#include "wifi_audit_screen.h"
#include "wifi_arp_screen.h"
#include "wifi_lan_screen.h"
#include "wifi_diagnostics_screen.h"
#include "wifi_screen.h"
#include "camera_screen.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "time_screen.h"
#include "date_time_screen.h"
#include "alarm_screen.h"
#include "stopwatch_screen.h"
#include "timer_screen.h"
#include "calendar_screen.h"
#include <cstring>

#include "tools_screen.h"
#include "api_tools_screen.h"
#include "scan_screen.h"
#include "mouse_screen.h"
#include "pager_screen.h"
#include "evil_twin_screen.h"
#include "task_manager.h"
#include "deauther_screen.h"
#include "arp_mitm_screen.h"
#include "ble_pair_screen.h"
#include "ble_spoof_screen.h"
#include "espnow_screen.h"
#include "mic_screen.h"
#include "voice_screen.h"
#include "webpanel_screen.h"
#include "wpa3_sae_screen.h"
#include "layout_manager_screen.h"
#include "sd_manager_screen.h"
#include "encryption_screen.h"
#include "vault_screen.h"
#include "idwallet_screen.h"
#include "diagnostics_screen.h"
#include "wardriver_screen.h"
#include "radio_analyze_screen.h"
#include <lvgl.h>

namespace {
using OpenAction=void(*)();
const OpenAction actions[]={
#define ROOT_TOOL(key,label,kind,action) action,
#define CHILD_TOOL(key,ref,parent,label,action) action,
#include "shortcut_registry_entries.inc"
#undef ROOT_TOOL
#undef CHILD_TOOL
};
static_assert(sizeof(actions)/sizeof(*actions)==TOOL_CATALOG_COUNT,"Tool inventory mismatch");
lv_obj_t* folder=nullptr;
lv_obj_t* folder_status=nullptr;
ToolLaunchOrigin launch_origin=ToolLaunchOrigin::None;
unsigned launch_id=TOOL_CATALOG_COUNT;
lv_obj_t* launch_root=nullptr;
bool time_child=false;
}
bool tool_catalog_available(unsigned index){
    auto* e=tool_catalog_entry(index);if(!e)return false;
    int root=layout_tool_id(e->parent?e->parent:e->reference);
    return root>=0&&!layout_config().hidden[root]&&tool_policy_enabled(e->reference);
}
void clock_screen_show();
bool tool_launch_from_tools(){return launch_origin==ToolLaunchOrigin::Tools||launch_origin==ToolLaunchOrigin::Shortcuts||launch_origin==ToolLaunchOrigin::Recent;}
void tool_launch_clear(){launch_origin=ToolLaunchOrigin::None;launch_id=TOOL_CATALOG_COUNT;launch_root=nullptr;time_child=false;}
void tool_launch_set_origin(ToolLaunchOrigin origin){tool_launch_clear();launch_origin=origin;}
void tool_launch_capture_root(){launch_root=lv_screen_active();}
bool tool_launch_return_to_origin(){
    const auto origin=launch_origin;
    if(origin!=ToolLaunchOrigin::Shortcuts&&origin!=ToolLaunchOrigin::Home&&origin!=ToolLaunchOrigin::Recent&&origin!=ToolLaunchOrigin::HomeRecent)return false;
    tool_launch_clear();
    if(origin==ToolLaunchOrigin::Shortcuts&&tool_shortcuts_resume())return true;
    if(origin==ToolLaunchOrigin::Recent){recent_tools_resume();return true;}
    clock_screen_show();return true;
}
bool tool_launch_direct_child(const char* parent){
    if((launch_origin!=ToolLaunchOrigin::Shortcuts&&launch_origin!=ToolLaunchOrigin::Recent&&launch_origin!=ToolLaunchOrigin::HomeRecent)||launch_root!=lv_screen_active())return false;
    const auto* entry=tool_catalog_entry(launch_id);
    return entry&&entry->parent&&!strcmp(entry->parent,parent);
}
bool tool_launch_home_root(){return (launch_origin==ToolLaunchOrigin::Home||launch_origin==ToolLaunchOrigin::HomeRecent)&&launch_root==lv_screen_active();}
bool tool_launch_home_recent(){return launch_origin==ToolLaunchOrigin::HomeRecent;}
bool tool_launch_time_child(){return time_child;}
bool tool_catalog_open(unsigned index){
    if(!tool_catalog_available(index))return false;
    const bool catalog=tools_screen_is_active(), shortcut=tool_shortcuts_active(), recent=recent_tools_active();
    const uint32_t started=lv_tick_get();
    auto* before=lv_screen_active();
    if(catalog||shortcut||recent){tool_launch_set_origin(recent?ToolLaunchOrigin::Recent:shortcut?ToolLaunchOrigin::Shortcuts:ToolLaunchOrigin::Tools);launch_id=index;}
    crash_mark(CrashLane::UI,tool_catalog_entry(index)->reference,tool_catalog_entry(index)->label,"Launch tool");
    actions[index]();
    if(lv_screen_active()==before){auto owner=screen_owner_get(before);crash_mark(CrashLane::UI,owner.tool,owner.screen,"Ready");}
    if(lv_screen_active()!=before){
        CALLISTO_LOG(index, Info, Launch, lv_tick_get()-started);
        recent_tools_note(index);
    }
    if(catalog||shortcut||recent){
        if(lv_screen_active()!=before)tool_launch_capture_root();
        else tool_launch_clear();
    }
    return true;
}
bool tool_catalog_open_home_recent(unsigned index){
    if(!tool_catalog_available(index))return false;
    auto* before=lv_screen_active();
    tool_launch_set_origin(ToolLaunchOrigin::HomeRecent);launch_id=index;
    crash_mark(CrashLane::UI,tool_catalog_entry(index)->reference,tool_catalog_entry(index)->label,"Launch tool");
    actions[index]();
    if(lv_screen_active()==before){auto owner=screen_owner_get(before);crash_mark(CrashLane::UI,owner.tool,owner.screen,"Ready");}
    if(lv_screen_active()==before){tool_launch_clear();return false;}
    tool_launch_capture_root();return true;
}
bool tool_catalog_open(ToolId id){return tool_catalog_open(static_cast<unsigned>(id));}
bool tool_catalog_open_from_folder(ToolId id){
    unsigned index=static_cast<unsigned>(id);
    const auto* entry=tool_catalog_entry(index);
    if(!entry||!entry->parent||!tool_policy_enabled(entry->reference))return false;
    if(!strcmp(entry->parent,"Time Tools"))time_child=true;
    const uint32_t started=lv_tick_get();
    auto* before=lv_screen_active();
    crash_mark(CrashLane::UI,entry->reference,entry->label,"Launch tool");
    actions[index]();
    if(lv_screen_active()==before){auto owner=screen_owner_get(before);crash_mark(CrashLane::UI,owner.tool,owner.screen,"Ready");}
    if(lv_screen_active()!=before){
        CALLISTO_LOG(index, Info, Launch, lv_tick_get()-started);
        recent_tools_note(index);
    }
    return true;
}
bool tool_folder_active(){return folder&&lv_screen_active()==folder;}
bool tool_folder_back(){if(!tool_folder_active())return false;tools_screen_show();return true;}
bool tool_folder_return(const char* parent){if(tool_launch_direct_child(parent))return tool_launch_return_to_origin();return tool_folder_show(parent);}
bool tool_folder_show(const char* parent){
    parent=canonical_tool_reference(parent);
    int root=tool_catalog_index(parent);
    if(root<0||unsigned(root)>=TOOL_ROOT_COUNT||tool_catalog_entry(root)->kind!=ToolKind::Folder||
       !tool_catalog_available(root))return false;
    if(!folder){
        folder=lv_obj_create(nullptr);lv_obj_set_style_bg_color(folder,lv_color_black(),0);
        lv_obj_set_style_pad_all(folder,28,0);lv_obj_set_style_pad_row(folder,12,0);
        lv_obj_set_flex_flow(folder,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(folder,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(folder,[](lv_event_t* e){
            auto* in=lv_event_get_indev(e);if(in&&lv_indev_get_gesture_dir(in)==LV_DIR_TOP&&!lv_obj_is_scrolling(folder))tool_folder_back();
        },LV_EVENT_GESTURE,nullptr);
    }
    lv_obj_clean(folder);
    auto* title=lv_label_create(folder);lv_label_set_text(title,parent);
    lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_set_style_text_color(title,lv_color_white(),0);
    unsigned shown=0;
    for(unsigned i=TOOL_ROOT_COUNT;i<TOOL_CATALOG_COUNT;++i){
        auto* e=tool_catalog_entry(i);if(strcmp(e->parent,parent)||!tool_policy_enabled(e->reference))continue;
        ++shown;
        auto* b=lv_button_create(folder);lv_obj_set_size(b,350,60);
        auto* l=lv_label_create(b);lv_label_set_text(l,e->label);lv_obj_center(l);
        if(auto* icon=gps_tool_icon_create(b,i,true))lv_obj_align(icon,LV_ALIGN_LEFT_MID,8,0);
        lv_obj_add_event_cb(b,[](lv_event_t* ev){
            tool_catalog_open_from_folder(static_cast<ToolId>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev))));
            if(tool_folder_active()&&folder_status)lv_label_set_text(folder_status,"Tool busy or unavailable");
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
    }
    folder_status=lv_label_create(folder);lv_label_set_text(folder_status,shown?"":"No enabled subtools");
    lv_obj_set_style_text_color(folder_status,lv_color_white(),0);
    screen_owner_set(folder,parent,"Tool folder");lv_obj_scroll_to_y(folder,0,LV_ANIM_OFF);lv_screen_load(folder);return true;
}
