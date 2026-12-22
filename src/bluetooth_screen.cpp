#include "screen_owner.h"
#include "radio_control_ui.h"
#include "radio_manager.h"
#include "bluetooth_screen.h"
#include "bluetooth_manager.h"
#include "ble_smart_link_gatt.h"
#include "ble_smart_link_manager.h"
#include "connectivity_manager.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "webpanel.h"

#include <LilyGoLib.h>
#include <esp_bt.h>
#include <cstdio>
#include <cstring>


// Core Bluetooth radio screen shared by Tools and the radio navigation stack.
// The Bluetooth Manager owns manual power independently of scan consumers.
static lv_obj_t *bt_screen_root;
static lv_obj_t *toggle_sw;
static lv_obj_t *status_label;

static lv_obj_t *val_mode;
static lv_obj_t *val_status;
static lv_obj_t *val_mac;
static lv_obj_t *val_tx_power;
static lv_obj_t *val_scans;
static lv_obj_t *val_scan_type;
static lv_obj_t *val_connections;
static lv_obj_t *pairing_cover,*pairing_message,*pairing_number,*pairing_details,*pairing_time,*pairing_accept,*pairing_cancel;
static lv_timer_t* pairing_timer=nullptr;
static lv_obj_t* pairing_forget=nullptr;
static lv_obj_t* pairing_keep=nullptr;
static SmartLinkState shown_link_state=SmartLinkState::StorageError;
static bool manager_menu=false,forget_confirm=false;
static SmartLinkTrust menu_trust=SmartLinkTrust::Empty;
static uint32_t shown_generation=0,shown_number=0;
static SmartGattState shown_state=SmartGattState::Idle;
static SmartGattEnd shown_end=SmartGattEnd::None;
static uint32_t shown_seconds=UINT32_MAX;
static SmartGattDiagnostics shown_diag{};
static bool shown_details=false;

bool bluetooth_screen_pairing_visible(){
    return pairing_cover&&bluetooth_screen_is_active()&&!lv_obj_has_flag(pairing_cover,LV_OBJ_FLAG_HIDDEN);
}
bool bluetooth_screen_pairing_allowed(){
    return bluetooth_screen_pairing_visible()&&!pin_lock_active()&&!power_screen_off()&&
        !power_screen_locked()&&!power_shutting_down()&&!webpanel_is_running();
}
bool bluetooth_screen_setup_visible(){return bluetooth_screen_pairing_visible()&&!manager_menu;}
static void pairing_close(){
    if(!smart_gatt_persistent())smart_gatt_stop();manager_menu=forget_confirm=false;shown_generation=shown_number=0;
    shown_state=SmartGattState::Idle;shown_end=SmartGattEnd::None;shown_seconds=UINT32_MAX;shown_diag={};shown_details=false;
    if(pairing_timer){lv_timer_delete(pairing_timer);pairing_timer=nullptr;}
    if(pairing_cover){
        auto* old=pairing_cover;
        // Clear the displayed number before the deferred deletion and hide
        // immediately. No pairing UI allocations persist between sessions.
        if(pairing_number)lv_label_set_text(pairing_number,"");
        lv_obj_add_flag(old,LV_OBJ_FLAG_HIDDEN);
        pairing_cover=pairing_message=pairing_number=pairing_details=pairing_time=pairing_accept=pairing_cancel=pairing_forget=pairing_keep=nullptr;
        lv_obj_delete_async(old);
    }
}
static const char* pairing_end_message(SmartGattEnd end){
    switch(end){
        case SmartGattEnd::Timeout:return "Setup timed out";
        case SmartGattEnd::Disconnected:return "Phone disconnected";
        case SmartGattEnd::Rejected:return "Pairing declined";
        case SmartGattEnd::Security:return "Secure pairing failed";
        case SmartGattEnd::Busy:return "Bluetooth busy or unavailable";
        case SmartGattEnd::Driver:return "Bluetooth setup failed";
        case SmartGattEnd::ContextLost:return "Local approval cancelled";
        case SmartGattEnd::Protocol:return "GATT protocol rejected";
        case SmartGattEnd::TransportTimeout:return "Link transfer timed out";
        case SmartGattEnd::IndicationFailed:return "GATT indication failed";
        case SmartGattEnd::SubscriptionLost:return "GATT subscription lost";
        case SmartGattEnd::CocFailed:return "CoC channel closed or failed";
        case SmartGattEnd::TrustSaved:return "Phone trusted\nEnrollment saved";
        case SmartGattEnd::TrustMismatch:return "Trusted bond not matched";
        case SmartGattEnd::TrustStorage:return "Trust storage failed";
        default:return "Setup stopped";
    }
}
static void manager_refresh(const char* notice=nullptr){
    menu_trust=smart_link_manager_trust();manager_menu=true;
    lv_label_set_text(pairing_number,"");lv_label_set_text(pairing_time,"");
    lv_obj_clear_flag(pairing_accept,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_state(pairing_accept,LV_STATE_DISABLED);
    if(forget_confirm){
        lv_label_set_text(pairing_message,"Forget trusted phone?");
        lv_label_set_text(pairing_details,"Bluetooth bond remains.\nSmart Link trust will be removed.");
        lv_label_set_text(lv_obj_get_child(pairing_accept,0),"Forget");
        lv_label_set_text(lv_obj_get_child(pairing_cancel,0),"Back");
        if(pairing_forget)lv_obj_add_flag(pairing_forget,LV_OBJ_FLAG_HIDDEN);
        if(pairing_keep)lv_obj_add_flag(pairing_keep,LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(pairing_message,menu_trust==SmartLinkTrust::Trusted?"Trusted phone enrolled":
        menu_trust==SmartLinkTrust::Empty?"No trusted phone":"Trust storage unavailable");
    const auto link=smart_link_manager_status();
    shown_link_state=link.state;
    if(menu_trust==SmartLinkTrust::Trusted&&link.state==SmartLinkState::Online)
        lv_label_set_text_fmt(pairing_message,"Phone connected (%s)",link.transport==smart_link::Transport::Coc?"CoC":"GATT");
    lv_label_set_text(pairing_details,notice?notice:
        menu_trust==SmartLinkTrust::Trusted?smart_link_state_name(smart_link_manager_status().state):
        menu_trust==SmartLinkTrust::Empty?"Enroll one Android phone":"Retry Forget to clear trust");
    lv_label_set_text(lv_obj_get_child(pairing_accept,0),menu_trust==SmartLinkTrust::Trusted?"Connect":"Enroll phone");
    lv_label_set_text(lv_obj_get_child(pairing_cancel,0),"Close");
    if(menu_trust==SmartLinkTrust::Unavailable)lv_obj_add_flag(pairing_accept,LV_OBJ_FLAG_HIDDEN);
    if(pairing_keep){
        if(menu_trust==SmartLinkTrust::Trusted){
            lv_obj_clear_flag(pairing_keep,LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(lv_obj_get_child(pairing_keep,0),smart_link_manager_enabled()?"Disable link":"Keep connected");
        }else lv_obj_add_flag(pairing_keep,LV_OBJ_FLAG_HIDDEN);
    }
    if(pairing_forget){
        if(menu_trust==SmartLinkTrust::Empty)lv_obj_add_flag(pairing_forget,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(pairing_forget,LV_OBJ_FLAG_HIDDEN);
    }
}
static void pairing_refresh(lv_timer_t*){
    if(!bluetooth_screen_pairing_visible())return;
    if(!bluetooth_screen_pairing_allowed()){pairing_close();return;}
    if(manager_menu){
        if(!forget_confirm&&menu_trust==SmartLinkTrust::Trusted){
            const auto s=smart_link_manager_status();
            if(s.state!=shown_link_state){
                shown_link_state=s.state;
                if(s.state==SmartLinkState::Online)lv_label_set_text_fmt(pairing_message,"Phone connected (%s)",s.transport==smart_link::Transport::Coc?"CoC":"GATT");
                else lv_label_set_text(pairing_message,s.state==SmartLinkState::Disabled?"Trusted phone enrolled":smart_link_state_name(s.state));
                lv_label_set_text(pairing_details,smart_link_state_name(s.state));
            }
            // Preserve notices and show the countdown without rereading flash.
            if(s.retry_ms&&s.state==SmartLinkState::Backoff)lv_label_set_text_fmt(pairing_details,"Retry in %lu s",(unsigned long)((s.retry_ms+999)/1000));
            else if(s.state==SmartLinkState::Online){
                const auto connectivity=connectivity_manager_status();
                char detail[120];snprintf(detail,sizeof(detail),"%s | %s\n%s",ble_interval_name(s.interval),
                    connectivity_phone_name(connectivity),connectivity_route_name(connectivity.internet));
                if(strcmp(lv_label_get_text(pairing_details),detail))lv_label_set_text(pairing_details,detail);
            }
        }
        return;
    }
    const auto s=smart_gatt_snapshot();
    const bool duplex=(s.diagnostics.transport.features&smart_link::DuplexRecords)!=0;
    const bool test=s.state==SmartGattState::Ready&&duplex&&(s.diagnostics.transport.phase==smart_link::Phase::Active||s.diagnostics.transport.phase==smart_link::Phase::CocActive);
    const char* message="";
    switch(s.state){
        case SmartGattState::Advertising:message="Connect from Android\nLook for CALLISTO";break;
        case SmartGattState::Securing:message="Waiting for secure pairing";break;
        case SmartGattState::Compare:message="Confirm only if the phone\nshows the same number";break;
        case SmartGattState::Confirming:message="Confirm on your phone";break;
        case SmartGattState::BondApproval:message="Secure existing bond\nAllow this test session?";break;
        case SmartGattState::TrustApproval:message="Secure bond verified\nTrust this phone?";break;
        case SmartGattState::Ready:
            switch(s.diagnostics.transport.phase){
                case smart_link::Phase::AwaitHello:message=s.purpose==SmartGattPurpose::TrustedTest?"Trusted test session ready\nWaiting for Hello":"Secure test session ready\nWaiting for Hello";break;
                case smart_link::Phase::AwaitSelection:message="Capabilities negotiated\nSelect transport";break;
                case smart_link::Phase::Active:message=duplex?"GATT fallback ready\nDuplex test":"GATT fallback ready\nEcho test only";break;
                case smart_link::Phase::AwaitCoc:message="CoC selected\nWaiting for phone socket";break;
                case smart_link::Phase::CocActive:message=duplex?"L2CAP CoC ready\nDuplex test":"L2CAP CoC ready\nEcho test only";break;
            }
            break;
        case SmartGattState::Stopping:message="Stopping Bluetooth setup...";break;
        case SmartGattState::Ended:message=pairing_end_message(s.end);break;
        default:message="Bluetooth setup unavailable";break;
    }
    if(s.state!=shown_state||s.end!=shown_end||s.generation!=shown_generation||s.number!=shown_number||
       s.diagnostics.transport.phase!=shown_diag.transport.phase){
        lv_label_set_text(pairing_message,message);
        if(s.state==SmartGattState::Compare)lv_label_set_text_fmt(pairing_number,"%06lu",(unsigned long)s.number);
        else lv_label_set_text(pairing_number,"");
        shown_generation=s.generation;shown_number=s.number;shown_state=s.state;shown_end=s.end;
        const bool confirm=s.state==SmartGattState::Compare||s.state==SmartGattState::BondApproval||s.state==SmartGattState::TrustApproval;
        lv_label_set_text(lv_obj_get_child(pairing_accept,0),test?"Send test":s.state==SmartGattState::TrustApproval?"Trust phone":"Confirm");
        if(confirm||test)lv_obj_clear_flag(pairing_accept,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(pairing_accept,LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(lv_obj_get_child(pairing_cancel,0),
            s.state==SmartGattState::Ended||s.state==SmartGattState::Idle?"Close":s.state==SmartGattState::Ready?"Stop":"Cancel");
    }
    if(test&&!smart_link_can_send(s.generation))lv_obj_add_state(pairing_accept,LV_STATE_DISABLED);
    else lv_obj_remove_state(pairing_accept,LV_STATE_DISABLED);
    const auto& d=s.diagnostics;const auto& t=d.transport;const auto& old=shown_diag.transport;
    const bool coc=t.selected==smart_link::Transport::Coc;
    const auto& c=d.coc;const auto& oc=shown_diag.coc;
    const bool details=s.state==SmartGattState::Ready||
        ((s.state==SmartGattState::Stopping||s.state==SmartGattState::Ended)&&(t.frame_limit||d.rejected_writes||d.busy_writes));
    if(details&&(details!=shown_details||t.selected!=old.selected||t.frame_limit!=old.frame_limit||t.rx_frames!=old.rx_frames||t.tx_frames!=old.tx_frames||
       t.rx_bytes!=old.rx_bytes||t.tx_bytes!=old.tx_bytes||d.busy_writes!=shown_diag.busy_writes||d.rejected_writes!=shown_diag.rejected_writes||
       c.rx_frames!=oc.rx_frames||c.tx_frames!=oc.tx_frames||c.rx_bytes!=oc.rx_bytes||c.tx_bytes!=oc.tx_bytes||c.stalls!=oc.stalls||c.denied!=oc.denied)){
        if(coc)lv_label_set_text_fmt(pairing_details,"RX %lu B / %lu frames\nTX %lu B / %lu frames\nStalls %lu  Denied %lu",
            (unsigned long)c.rx_bytes,(unsigned long)c.rx_frames,(unsigned long)c.tx_bytes,(unsigned long)c.tx_frames,
            (unsigned long)c.stalls,(unsigned long)c.denied);
        else lv_label_set_text_fmt(pairing_details,"RX %lu B / %lu frames\nTX %lu B / %lu frames\nBusy %lu  Rejected %lu",
            (unsigned long)t.rx_bytes,(unsigned long)t.rx_frames,(unsigned long)t.tx_bytes,(unsigned long)t.tx_frames,
            (unsigned long)d.busy_writes,(unsigned long)d.rejected_writes);
    }else if(!details&&shown_details)lv_label_set_text(pairing_details,"");
    shown_details=details;shown_diag=d;
    const auto seconds=(s.remaining_ms+999)/1000;
    if(shown_seconds!=seconds){
        shown_seconds=seconds;
        if(seconds)lv_label_set_text_fmt(pairing_time,"%lu s remaining",(unsigned long)seconds);
        else lv_label_set_text(pairing_time,"");
    }
}
static lv_obj_t* pairing_button(lv_obj_t* parent,const char* text,int w,int x,int y,lv_event_cb_t cb){
    auto* button=lv_button_create(parent);if(!button)return nullptr;
    lv_obj_set_size(button,w,48);lv_obj_align(button,LV_ALIGN_CENTER,x,y);
    auto* label=lv_label_create(button);if(!label){lv_obj_delete(button);return nullptr;}
    lv_label_set_text(label,text);lv_obj_center(label);
    lv_obj_add_event_cb(button,cb,LV_EVENT_CLICKED,nullptr);return button;
}
static bool create_pairing_dialog(bool manager=false);
static void pairing_start(lv_event_t*){
    if(pin_lock_active()||power_screen_off()||power_screen_locked()||power_shutting_down()||webpanel_is_running())return;
    if(pairing_cover||!smart_link_manager_yield()||!create_pairing_dialog())return;
    lv_label_set_text(pairing_message,"Starting Bluetooth setup...");
    smart_gatt_start();pairing_refresh(nullptr);
}
static void manager_start(lv_event_t*){
    if(pin_lock_active()||power_screen_off()||power_screen_locked()||power_shutting_down()||webpanel_is_running())return;
    if(pairing_cover||!create_pairing_dialog(true))return;
    if(!connectivity_manager_status().phone_fresh)connectivity_manager_refresh_phone();
    manager_refresh();
}
static bool create_pairing_dialog(bool manager){
    pairing_cover=lv_obj_create(bt_screen_root);
    if(!pairing_cover)return false;
    lv_obj_set_size(pairing_cover,lv_pct(100),lv_pct(100));lv_obj_center(pairing_cover);
    lv_obj_set_style_bg_color(pairing_cover,lv_color_black(),0);lv_obj_set_style_bg_opa(pairing_cover,LV_OPA_COVER,0);
    lv_obj_set_style_text_color(pairing_cover,lv_color_white(),0);
    lv_obj_set_style_border_width(pairing_cover,0,0);lv_obj_set_style_radius(pairing_cover,0,0);
    lv_obj_clear_flag(pairing_cover,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(pairing_cover);
    pairing_message=lv_label_create(pairing_cover);
    pairing_number=lv_label_create(pairing_cover);
    pairing_details=lv_label_create(pairing_cover);
    pairing_time=lv_label_create(pairing_cover);
    if(!title||!pairing_message||!pairing_number||!pairing_details||!pairing_time){pairing_close();return false;}
    lv_label_set_text(title,"BLE Smart Link");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_28,0);lv_obj_align(title,LV_ALIGN_CENTER,0,-138);
    lv_obj_set_width(pairing_message,300);
    lv_obj_set_style_text_align(pairing_message,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_font(pairing_message,&lv_font_montserrat_18,0);
    lv_obj_align(pairing_message,LV_ALIGN_CENTER,0,-65);
    lv_obj_set_style_text_font(pairing_number,&lv_font_montserrat_36,0);
    lv_obj_align(pairing_number,LV_ALIGN_CENTER,0,0);
    lv_obj_set_width(pairing_details,300);lv_obj_set_style_text_align(pairing_details,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_font(pairing_details,&lv_font_montserrat_14,0);
    lv_label_set_text(pairing_details,"");lv_obj_align(pairing_details,LV_ALIGN_CENTER,0,0);
    lv_obj_align(pairing_time,LV_ALIGN_CENTER,0,48);
    pairing_accept=pairing_button(pairing_cover,"Confirm",140,-77,111,[](lv_event_t*){
        if(bluetooth_screen_pairing_allowed()){
            if(manager_menu){
                if(forget_confirm){
                    forget_confirm=false;
                    const bool ok=smart_link_manager_forget();
                    manager_refresh(ok?"Smart Link trust removed":"Forget failed. Retry.");
                    return;
                }
                const bool ok=menu_trust==SmartLinkTrust::Trusted?smart_link_manager_connect():
                    menu_trust==SmartLinkTrust::Empty&&smart_link_manager_enroll();
                if(!ok){manager_refresh("Unable to start. Try again.");return;}
                manager_menu=false;
                if(pairing_forget)lv_obj_add_flag(pairing_forget,LV_OBJ_FLAG_HIDDEN);
                if(pairing_keep)lv_obj_add_flag(pairing_keep,LV_OBJ_FLAG_HIDDEN);
                shown_state=SmartGattState::Idle;shown_generation=0;shown_end=SmartGattEnd::None;
                shown_seconds=UINT32_MAX;shown_diag={};shown_details=false;
                lv_label_set_text(pairing_details,"");
            }else if(shown_state==SmartGattState::Ready){
                const uint8_t fixture[]={0xa5};
                smart_link_send(shown_generation,fixture,sizeof(fixture));
            }else smart_gatt_confirm(shown_generation,shown_number,true);
        }
        pairing_refresh(nullptr);
    });
    pairing_cancel=pairing_button(pairing_cover,"Cancel",140,77,111,[](lv_event_t*){
        if(manager_menu&&forget_confirm&&bluetooth_screen_pairing_allowed()){
            forget_confirm=false;manager_refresh();return;
        }
        if(bluetooth_screen_pairing_allowed()&&(shown_state==SmartGattState::Compare||shown_state==SmartGattState::BondApproval||shown_state==SmartGattState::TrustApproval))
            smart_gatt_confirm(shown_generation,shown_number,false);
        pairing_close();
    });
    if(manager)pairing_forget=pairing_button(pairing_cover,"Forget phone",140,77,48,[](lv_event_t*){
        if(manager_menu&&bluetooth_screen_pairing_allowed()){forget_confirm=true;manager_refresh();}
    });
    if(manager)pairing_keep=pairing_button(pairing_cover,"Keep connected",146,-77,48,[](lv_event_t*){
        if(!manager_menu||forget_confirm||!bluetooth_screen_pairing_allowed())return;
        const bool ok=smart_link_manager_set_enabled(!smart_link_manager_enabled());
        manager_refresh(ok?nullptr:"Link setting failed. Retry Forget.");
    });
    if(!pairing_accept||!pairing_cancel||(manager&&(!pairing_forget||!pairing_keep))){pairing_close();return false;}
    pairing_timer=lv_timer_create(pairing_refresh,200,nullptr);
    if(!pairing_timer){pairing_close();return false;}
    return true;
}
static void create_pairing_ui(){
    pairing_button(bt_screen_root,"Pair phone",140,-76,171,pairing_start);
    pairing_button(bt_screen_root,"Smart Link",140,76,171,manager_start);
    lv_obj_add_event_cb(bt_screen_root,[](lv_event_t*){pairing_close();},LV_EVENT_SCREEN_UNLOADED,nullptr);
}

static bool radio_is_on(){return radio_control_powered(RadioKind::Bluetooth);}

static const char *bt_status_name()
{
    switch (esp_bt_controller_get_status()) {
    case ESP_BT_CONTROLLER_STATUS_IDLE:    return "Idle";
    case ESP_BT_CONTROLLER_STATUS_INITED:  return "Inited";
    case ESP_BT_CONTROLLER_STATUS_ENABLED: return !bluetooth_manager_ready() ? "Host not ready" : ble_scan_confirmed() ? "Scanning" : ble_host_connections() ? "Connected" : ble_host_advertising() ? "Advertising" : "Enabled";
    default:                               return "?";
    }
}

static void update_status()
{
    lv_label_set_text(status_label,radio_control_status(RadioKind::Bluetooth));
}

// Convert the ESP-IDF BLE TX power enum to dBm. Levels are 3 dBm apart;
// ESP_PWR_LVL_N0 (value 4) corresponds to 0 dBm, so dBm = (level - 4) * 3.
static int tx_power_dbm_from_level(esp_power_level_t level)
{
    return ((int)level - (int)ESP_PWR_LVL_N0) * 3;
}

static void make_data_row(lv_obj_t *parent, const char *field, lv_obj_t **val_out)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 36);
    lv_obj_set_style_bg_color(row, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 0, LV_PART_MAIN);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
    lv_obj_set_style_border_color(row, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(row, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(row, 0, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(row);
    lv_obj_set_style_text_color(lbl, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(lbl, field);
    lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *val = lv_label_create(row);
    lv_obj_set_style_text_color(val, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(val, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(val, "--");
    lv_obj_align(val, LV_ALIGN_RIGHT_MID, 0, 0);

    *val_out = val;
}

static void on_bt_update(lv_timer_t *)
{
    // Skip entirely when the screen isn't visible — none of the work
    // below (esp_bt_controller_get_status + bluetooth_manager_address +
    // esp_ble_tx_power_get + ble_scan_consumer_count) is observable.
    // Toggle state re-syncs within 1 s of opening the screen.
    if (!bluetooth_screen_is_active()) return;

    // Reconcile the toggle with whatever the controller is *actually* doing.
    // Another module (wardriver, airtag) may bring the radio up or down
    // outside our toggle's knowledge — match the switch to the real state
    // so the UI never lies about what's running.
    bool on_now = radio_is_on();
    radio_mode_refresh(toggle_sw,RadioKind::Bluetooth);
    update_status();
    if(radio_control_driver_busy()){lv_label_set_text(val_status,"Switching");return;}

    if (!on_now) {
        lv_label_set_text(val_mode,        "OFF");
        lv_label_set_text(val_status,      "Idle");
        lv_label_set_text(val_mac,         "--");
        lv_label_set_text(val_tx_power,    "--");
        lv_label_set_text(val_scans,       "0");
        lv_label_set_text(val_scan_type,   "--");
        lv_label_set_text(val_connections, "0");
        return;
    }

    // ESP32-S3 supports BLE only — no Classic. Naming it explicitly here
    // (rather than "Bluetooth") is clearer for anyone trying to debug
    // pairing issues from a phone that's expecting Classic.
    lv_label_set_text(val_mode,   "NimBLE");
    lv_label_set_text(val_status, bt_status_name());

    // Address is available only after the NimBLE host has synchronized.
    uint8_t mac[6]{};
    if (bluetooth_manager_address(mac)) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        lv_label_set_text(val_mac, buf);
    } else {
        lv_label_set_text(val_mac, "--");
    }

    // TX power — pulled fresh in case another module tuned it. The
    // "DEFAULT" type covers advertising and scan responses; connections
    // can override it per-handle but we don't accept connections here.
    esp_power_level_t lvl = esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_DEFAULT);
    char buf[16];
    snprintf(buf, sizeof(buf), "%+d dBm", tx_power_dbm_from_level(lvl));
    lv_label_set_text(val_tx_power, buf);

    // Only actual scanning consumers, not the manual power claim.
    snprintf(buf, sizeof(buf), "%d", ble_scan_consumer_count());
    lv_label_set_text(val_scans, buf);

    // The bluetooth_manager hard-codes passive scanning today; reflect
    // that here rather than reading a runtime value that doesn't exist.
    lv_label_set_text(val_scan_type, ble_scan_confirmed() ? "Passive" : ble_scan_active() ? "Waiting" : "--");

    snprintf(buf, sizeof(buf), "%u", ble_host_connections());
    lv_label_set_text(val_connections, buf);
}

void bluetooth_screen_create()
{
    bt_screen_root = owned_screen_create("Bluetooth","bluetooth");
    extern void layout_radio_gesture(lv_event_t*);
    lv_obj_add_event_cb(bt_screen_root,layout_radio_gesture,LV_EVENT_GESTURE,nullptr);
    lv_obj_set_style_bg_color(bt_screen_root, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(bt_screen_root, 0, LV_PART_MAIN);

    // Title — kept under 8 chars so it sits cleanly on the round display
    // at the 48 pt size used by the rest of the radio screens.
    lv_obj_t *title = lv_label_create(bt_screen_root);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, LV_PART_MAIN);
    lv_label_set_text(title, "Bluetooth");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

    toggle_sw=radio_mode_selector(bt_screen_root,RadioKind::Bluetooth);
    lv_obj_set_size(toggle_sw,132,46);
    lv_obj_align(toggle_sw,LV_ALIGN_TOP_MID,-90,72);

    status_label = lv_label_create(bt_screen_root);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_width(status_label,190);lv_obj_set_style_text_align(status_label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 70, 80);
    update_status();

    // Data panel — same dimensions and 7 rows as LoRa/WiFi so the table
    // bottom lands at the same y across all four radio screens.
    lv_obj_t *data_panel = lv_obj_create(bt_screen_root);
    lv_obj_set_size(data_panel, 350, 252);
    lv_obj_align(data_panel, LV_ALIGN_TOP_MID, 0, 136);
    lv_obj_set_style_bg_color(data_panel, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(data_panel, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(data_panel, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(data_panel, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(data_panel, 0, LV_PART_MAIN);
    lv_obj_clear_flag(data_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(data_panel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_layout(data_panel, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(data_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(data_panel, 0, LV_PART_MAIN);

    make_data_row(data_panel, "Mode",        &val_mode);
    make_data_row(data_panel, "Status",      &val_status);
    make_data_row(data_panel, "MAC",         &val_mac);
    make_data_row(data_panel, "TX Power",    &val_tx_power);
    make_data_row(data_panel, "Active Scans",&val_scans);
    make_data_row(data_panel, "Scan Type",   &val_scan_type);
    make_data_row(data_panel, "Connections", &val_connections);

    create_pairing_ui();

    // If the controller is already running (something else brought it
    // up before this screen was opened), reflect that on the toggle so
    // the very first frame doesn't show OFF over a live radio.
    radio_mode_refresh(toggle_sw,RadioKind::Bluetooth);

    lv_timer_create(on_bt_update, 1000, NULL);
}

void bluetooth_screen_show()
{
    lv_scr_load(bt_screen_root);
    on_bt_update(nullptr);
}

bool bluetooth_screen_is_active()
{
    return lv_screen_active() == bt_screen_root;
}

bool bluetooth_screen_is_powered()
{
    return bluetooth_manager_manual_powered();
}

void bluetooth_screen_set_powered(bool on)
{
    bluetooth_manager_set_powered(on);
    if (!toggle_sw) return;
    radio_mode_refresh(toggle_sw,RadioKind::Bluetooth);
    update_status();
    on_bt_update(nullptr);
}
