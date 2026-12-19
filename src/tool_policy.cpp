#include "assist_manager.h"
#include "gps_screen.h"
#include "adsb_screen.h"
#include "nfc_reader_manager.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "tool_policy.h"
#include "fault_recovery.h"
#include "layout_config.h"
#include "shortcut_registry.h"
#include "car_screen.h"
#include "map_screen.h"
#include "map_search_builder.h"
#include "map_search_screen.h"
#include "gps_navigation_screen.h"
#include "gps_manager.h"
#include "nfc_screen.h"
#include "nfc_emulator_screen.h"
#include "nfc_saved_screen.h"
#include "nfc_write_screen.h"
#include "nfc_memory_screen.h"
#include "nfc_diagnostics_screen.h"
#include "wifi_screen.h"
#include "wifi_lan_screen.h"
#include "alarm.h"
#include "timer_screen.h"
#include "stopwatch_screen.h"
#include "tools_screen.h"
#include "cam_audit.h"
#include <Preferences.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "wardriver_screen.h"
#include "scan_engine.h"
#include "pingsweep.h"
#include "wifi_manager.h"
#include "wifi_audit_screen.h"
#include "portscan.h"
#include "analyze_screen.h"
#include "radio_analyze_screen.h"
#include "bt_analyze_screen.h"
#include "band_scanner_screen.h"
#include "mouse_hid.h"
#include "usb_sd.h"
#include "sd_manager_screen.h"
#include "encryption_screen.h"
#include "vault_screen.h"
#include "idwallet_screen.h"
#include "pager.h"
#include "evil_twin.h"
#include "evil_portal.h"
#include "flock.h"
#include "phone_link.h"
#include "handshake.h"
#include "camera_screen.h"
#include "deauther_screen.h"
#include "arp_mitm_screen.h"
#include "ble_pair_screen.h"
#include "ble_pair_audit.h"
#include "ble_signatures.h"
#include "ble_spoof_screen.h"
#include "drone_screen.h"
#include "gatt_explorer_screen.h"
#include "rid_spoof_screen.h"
#include "mifare_screen.h"
#include "waterfall_screen.h"
#include "esp_now_link.h"
#include "adsb.h"
#include "mic_rec.h"
#include "meshtastic.h"
#include "lora_screen.h"
#include "voice_screen.h"
#include "webpanel.h"
#include "api_client.h"
#include "wpa3_sae_screen.h"
#ifdef TWATCH_ADDON_SDK
#include "package.h"
#include "json_session.h"
#endif
namespace {
static_assert(TOOL_CATALOG_COUNT<=64,"Expand policy bitmap for additional tools");
std::atomic<uint32_t> low{0},high{0};
std::vector<std::string> disabled; // UI owner only (add-on references)
int builtin(const char* ref){
    return tool_catalog_index(ref);
}
bool known(const char* ref){
    if(builtin(ref)>=0)return true;
#ifdef TWATCH_ADDON_SDK
    return ref&&twatch::addons::tool_reference(ref);
#else
    return false;
#endif
}
void publish(){
    uint32_t a=0,b=0;
    for(auto& ref:disabled){int i=builtin(ref.c_str());if(i>=0&&!tool_policy_protected(ref.c_str())){
        if(i<32)a|=uint32_t(1)<<i;else b|=uint32_t(1)<<(i-32);
    }}
    low.store(a);high.store(b);
}
void stop(const char* ref){
    auto is=[&](const char* name){return !strcmp(ref,name);};
    switch(static_cast<ToolId>(builtin(ref))){
        case ToolId::Adsb: adsb_screen_stop();return;
        case ToolId::Car: car_screen_stop();return;
        case ToolId::Map: maps::search_build_pause();map_search_stop();map_screen_stop();return;
        case ToolId::Waypoints: gps_manager_release(GpsClient::Waypoints);return;
        case ToolId::Track: gps_track_stop();return;
        case ToolId::NfcReader: nfc_tools_stop();nfc_write_screen_stop();nfc_memory_screen_stop();return;
        case ToolId::NfcWriter: nfc_write_screen_stop();return;
        case ToolId::NfcMemory: nfc_memory_screen_stop();return;
        case ToolId::Mifare: mifare_screen_stop();return;
        case ToolId::NfcEmulator: nfc_emulator_screen_stop();return;
        case ToolId::NfcSaved: nfc_saved_screen_stop();return;
        case ToolId::BleScanner: ble_signatures_stop();bpa_stop();ble_pair_screen_stop();return;
        case ToolId::Drone: drone_screen_stop();return;
        case ToolId::Gatt: gatt_explorer_screen_stop();return;
        case ToolId::BleTests: ble_spoof_screen_stop();return;
        case ToolId::Rid: rid_spoof_screen_stop();return;
        case ToolId::Networks: if(!camera_screen_is_active())pingsweep_stop();portscan_stop();return;
        case ToolId::Cameras: camera_screen_stop();return;
        case ToolId::Alarm: alarm_policy_stop();return;
        case ToolId::Stopwatch: stopwatch_policy_stop();return;
        case ToolId::Timer: timer_policy_stop();return;
        default: break;
    }
    if(is("WiFi Audit"))wifi_audit_screen_stop();
    else if(is("Wardriver"))wardriver_screen_stop();
    else if(is("Analyze")){radio_analyze_screen_stop();analyze_screen_stop();bt_analyze_screen_stop();waterfall_screen_stop();}
    else if(is("Scanner"))scan_engine_stop();
    else if(is("WiFi")){wifi_discovery_stop();pingsweep_stop();portscan_stop();camera_screen_stop();}
    else if(is("Mouse"))mouse_hid_stop();
    else if(is("Vault"))vault_screen_stop();
    else if(is("IDWallet"))idwallet_screen_stop();
    else if(is("SD Manager")){encryption_screen_stop();sd_manager_screen_stop();}
    else if(is("Pager"))pager_stop();
    else if(is("Meshtastic"))lora_screen_set_powered(false);
    else if(is("LoRa Radio"))lora_radio_screen_stop();
    else if(is("SX1262 Sub-GHz Radio")){subghz_radio_screen_stop();band_scanner_screen_stop();}
    else if(is("tool:wifi-audit/evil-twin")){evil_twin_stop();evil_portal_stop();}
    else if(is("tool:wifi-audit/pwn"))handshake_stop();
    else if(is("tool:wifi-audit/deauth"))deauther_screen_stop();
    else if(is("tool:wifi-audit/arp-mitm"))arp_mitm_screen_stop();
    else if(is("BLE Audit")){ble_signatures_stop();bpa_stop();ble_pair_screen_stop();drone_screen_stop();gatt_explorer_screen_stop();}
    else if(is("BLE Spoof")){ble_spoof_screen_stop();rid_spoof_screen_stop();}
    else if(is("NFC"))nfc_reader_stop_all();
    else if(is("tool:nfc/diagnostics"))nfc_diagnostics_screen_stop();
    else if(is("ESP-NOW"))esp_now_link_set_active(false);
    else if(is("API Tools")){adsb_screen_stop();api_client_stop();}
    else if(is("GPS"))gps_screen_power_off();
    else if(is("Mic Rec")){if(mic_rec_is_recording()&&!mic_rec_is_voice())mic_rec_stop();}
    else if(is("Assist")){assist_cancel_all();voice_screen_stop();}
    else if(is("Panel"))webpanel_stop();
    else if(is("tool:wifi-audit/wpa3-sae"))wpa3_sae_screen_stop();
#ifdef TWATCH_ADDON_SDK
    else if(twatch::addons::tool_reference(ref))json_tool_stop(ref);
#endif
}
}
bool tool_policy_protected(const char* ref){
    ref=canonical_tool_reference(ref);
    return ref&&(!strcmp(ref,"Time Tools")||!strcmp(ref,"Date & Time")||!strcmp(ref,"Bluetooth")||!strcmp(ref,"WiFi")||!strcmp(ref,"Task Manager")||!strcmp(ref,"Layout Manager")||
                 !strcmp(ref,"Tools Manager")||!strcmp(ref,"Add-on Manager")||!strcmp(ref,"Memory Details")||!strcmp(ref,"Diagnostics"));
}
bool tool_policy_configured_enabled(const char* ref){
    if(!ref||tool_policy_protected(ref))return true;
    int i=builtin(ref);
    if(i>=0)return !(i<32?(low.load()&(uint32_t(1)<<i)):(high.load()&(uint32_t(1)<<(i-32))));
#ifdef TWATCH_ADDON_SDK
    if(twatch::addons::tool_reference(ref))return std::find(disabled.begin(),disabled.end(),ref)==disabled.end();
#endif
    return true;
}
bool tool_policy_enabled(const char* ref){
    if(!tool_policy_configured_enabled(ref)||!recovery_tool_allowed(ref))return false;
    int i=builtin(ref);
    if((i==int(ToolId::NfcWriter)||i==int(ToolId::NfcMemory))&&!tool_policy_enabled("tool:nfc/reader"))return false;
    const auto* entry=i>=0?tool_catalog_entry(i):nullptr;
    return !entry||!entry->parent||(tool_policy_configured_enabled(entry->parent)&&recovery_tool_allowed(entry->parent));
}
void tool_policy_load(){
    Preferences p;disabled.clear();
    if(p.begin("tool_policy",true)){
        std::string data=p.getString("disabled","").c_str();p.end();
        for(size_t pos=0;pos<data.size();){
            size_t end=data.find('\n',pos);if(end==data.npos)end=data.size();
            auto ref=data.substr(pos,end-pos);
            // Migrate saved policy only: obsolete layout names remain ignored.
            const char* old_refs[]={"Evil Twin","Pwn","Deauth","ARP MitM","WPA3 SAE","tool:wifi/networks","tool:wifi/diagnostics","tool:wifi/cameras","tool:wifi/arp-audit"};
            const char* new_refs[]={"tool:wifi-audit/evil-twin","tool:wifi-audit/pwn","tool:wifi-audit/deauth","tool:wifi-audit/arp-mitm","tool:wifi-audit/wpa3-sae","tool:wifi-audit/networks","tool:wifi-audit/diagnostics","tool:wifi-audit/cameras","tool:wifi-audit/arp-audit"};
            for(unsigned i=0;i<sizeof(old_refs)/sizeof(*old_refs);++i)if(ref==old_refs[i]){ref=new_refs[i];break;}
            if(ref=="WiFi Networks / LAN")ref="tool:wifi-audit/networks";
            if(ref=="WiFi Network Diagnostics")ref="tool:wifi-audit/diagnostics";
            if(ref=="Sub-GHz Radio")ref="SX1262 Sub-GHz Radio";
            auto add=[&](const std::string& r){if(known(r.c_str())&&!tool_policy_protected(r.c_str())&&std::find(disabled.begin(),disabled.end(),r)==disabled.end())disabled.push_back(r);};
            if(ref=="WiFi"){for(unsigned i=5;i<9;++i)add(new_refs[i]);}
            else add(ref);
            pos=end+1;
        }
    }
    publish();
}
ToolPolicyApplyResult tool_policy_apply(const ToolPolicyChange* changes,size_t count){
    if((count&&!changes)||count>128)return ToolPolicyApplyResult::Invalid;
    bool changed=false;
    for(size_t i=0;i<count;++i){
        const auto& c=changes[i];
        if(!c.reference||!known(c.reference)||tool_policy_protected(c.reference))return ToolPolicyApplyResult::Invalid;
        for(size_t j=0;j<i;++j)if(!strcmp(c.reference,changes[j].reference))return ToolPolicyApplyResult::Invalid;
        if(tool_policy_configured_enabled(c.reference)!=c.expected)return ToolPolicyApplyResult::Conflict;
        changed|=c.enabled!=c.expected;
    }
    if(!changed)return ToolPolicyApplyResult::Ok;
    auto next=disabled;
    for(size_t i=0;i<count;++i){
        const auto& c=changes[i];if(c.enabled==c.expected)continue;
        if(c.enabled)next.erase(std::remove(next.begin(),next.end(),c.reference),next.end());
        else next.push_back(c.reference);
    }
    std::string data="\n";for(auto& entry:next)data+=entry+"\n";
    if(data.size()>3500)return ToolPolicyApplyResult::SaveFailed;
    Preferences p;if(!p.begin("tool_policy",false))return ToolPolicyApplyResult::SaveFailed;
    const bool ok=p.putString("disabled",data.c_str())==data.size();p.end();
    if(!ok)return ToolPolicyApplyResult::SaveFailed;
    disabled.swap(next);publish();
    // Publish the final policy before stopping any affected running tools.
    // A disabled WiFi Audit folder already stops every child, so do not
    // stop an explicitly disabled child twice in the same transaction.
    bool wifi_audit_disabled=false;
    for(size_t i=0;i<count;++i)if(changes[i].expected&&!changes[i].enabled&&!strcmp(changes[i].reference,"WiFi Audit"))wifi_audit_disabled=true;
    for(size_t i=0;i<count;++i){
        const auto& c=changes[i];if(!c.expected||c.enabled)continue;
        int id=builtin(c.reference);auto* entry=id>=0?tool_catalog_entry(id):nullptr;
        if(wifi_audit_disabled&&entry&&entry->parent&&!strcmp(entry->parent,"WiFi Audit"))continue;
        stop(c.reference);
        if(!strcmp(c.reference,"WiFi Audit"))for(unsigned j=TOOL_ROOT_COUNT;j<TOOL_CATALOG_COUNT;++j){
            auto* child=tool_catalog_entry(j);if(child->parent&&!strcmp(child->parent,c.reference))stop(child->reference);
        }
    }
    tools_screen_apply_layout();
    return ToolPolicyApplyResult::Ok;
}
bool tool_policy_set(const char* ref,bool enabled){
    if(!ref||!known(ref)||tool_policy_protected(ref))return false;
    const ToolPolicyChange change{ref,tool_policy_configured_enabled(ref),enabled};
    return tool_policy_apply(&change,1)==ToolPolicyApplyResult::Ok;
}
