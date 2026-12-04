#include "shortcut_registry.h"
#include "layout_config.h"
#include "tool_policy.h"
#include "calmati_remote_screen.h"
#include "adsb_screen.h"
#include "gps_screen.h"
#include "car_screen.h"
#include "map_screen.h"
#include "gps_navigation_screen.h"
#include "nfc_screen.h"
#include "nfc_write_screen.h"
#include "nfc_memory_screen.h"
#include "mifare_screen.h"
#include "ble_signature_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "rid_spoof_screen.h"
#include "wifi_audit_screen.h"
#include "wifi_tools_screen.h"
#include "wifi_screen.h"
#include "camera_screen.h"
#include "analyze_screen.h"
#include "bt_analyze_screen.h"
#include "waterfall_screen.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "radio_tool_ui.h"
#include "band_scanner_screen.h"
#include "threat_radar_screen.h"
#include "time_screen.h"
#include "alarm_screen.h"
#include "stopwatch_screen.h"
#include "timer_screen.h"
#include "calendar_screen.h"
#include "usb_sd_screen.h"
#include <cstring>

namespace {
using OpenAction=void(*)();
const OpenAction actions[]={
#define SHORTCUT_FEATURE(key,ref,parent,label,action) action,
#include "shortcut_registry_entries.inc"
#undef SHORTCUT_FEATURE
};
static_assert(sizeof(actions)/sizeof(*actions)==SHORTCUT_FEATURE_COUNT,"Shortcut inventory mismatch");
}
bool shortcut_feature_available(unsigned index){
    auto* e=shortcut_feature(index);if(!e)return false;
    int id=layout_tool_id(e->parent);
    return id>=0&&!layout_config().hidden[id]&&tool_policy_enabled(e->parent);
}
bool shortcut_feature_open(unsigned index){
    if(!shortcut_feature_available(index))return false;
    actions[index]();return true;
}
