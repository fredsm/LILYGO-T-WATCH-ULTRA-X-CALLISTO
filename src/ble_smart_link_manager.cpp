#include "ble_smart_link_manager.h"
#include "ble_smart_link_gatt.h"
#include <cstring>
#include <atomic>
#include <Arduino.h>
#include <WiFi.h>
#include "bluetooth_manager.h"
#include "radio_manager.h"
#include "radio_control.h"
#include "boot_recovery.h"
#ifdef TWATCH_SIMULATOR
#include <Preferences.h>
#else
#include <nvs.h>
#endif

namespace {
constexpr char ns[]="smart-link",key[]="trust-v1";
constexpr uint8_t version=1;
constexpr size_t record_size=34; // version, present flag, SHA-256
enum class Read:uint8_t { Missing, Ok, Error };
// A failed explicit revocation must not admit a new trusted session in this
// boot. Do not claim durable success if flash failed; user may retry Forget.
bool storage_blocked=false;
bool loaded=false,keep_connected=false,recovery_override=false;
SmartLinkTrust cached=SmartLinkTrust::Empty;
SmartLinkStatus status{};
std::atomic<bool> wifi_yield{false};
uint32_t retry_at=0,probe_at=0,power_token=0,probe_generation=0;
bool retry_pending=false,attempt_active=false,probe_sent=false,online=false,ever_online=false;
uint8_t failures=0;
uint32_t last_rx=0,last_tx=0;
void reset_session(){
    if(power_token)ble_link_detach(power_token);
    power_token=probe_generation=probe_at=last_rx=last_tx=0;
    probe_sent=online=false;status.generation=0;status.transport=smart_link::Transport::None;
    status.interval=BleInterval::Unknown;status.features=status.frame_limit=0;
}
void backoff(uint32_t delay){
    retry_pending=true;retry_at=millis()+delay;
}
void failed_attempt(){
    static constexpr uint32_t waits[]={2000,5000,15000,30000,60000};
    backoff(waits[failures]);if(failures<4)++failures;
    attempt_active=false;reset_session();
}
bool request_wifi_yield(bool ui){
    if(!smart_link_manager_wifi_yieldable())return false;
    if(ui)return smart_link_manager_yield()&&!bluetooth_manager_powered();
    wifi_yield=true;return false; // worker must retry after UI quiesces the link
}

#ifdef TWATCH_SIMULATOR
bool fail_read=false,fail_write=false;
Read read_record(uint8_t (&out)[record_size]){
    if(fail_read)return Read::Error;
    Preferences prefs;if(!prefs.begin(ns,true))return Read::Error;
    const bool exists=prefs.isKey(key);
    const size_t n=prefs.getBytesLength(key);
    const bool ok=n==sizeof(out)&&prefs.getBytes(key,out,sizeof(out))==sizeof(out);
    prefs.end();return !exists?Read::Missing:ok?Read::Ok:Read::Error;
}
bool write_record(const uint8_t (&record)[record_size]){
    if(fail_write)return false;
    Preferences prefs;if(!prefs.begin(ns,false))return false;
    const bool ok=prefs.putBytes(key,record,sizeof(record))==sizeof(record);
    prefs.end();return ok;
}
#else
Read read_record(uint8_t (&out)[record_size]){
    nvs_handle_t h{};
    auto rc=nvs_open(ns,NVS_READONLY,&h);
    if(rc==ESP_ERR_NVS_NOT_FOUND)return Read::Missing;
    if(rc!=ESP_OK)return Read::Error;
    size_t n=sizeof(out);rc=nvs_get_blob(h,key,out,&n);nvs_close(h);
    if(rc==ESP_ERR_NVS_NOT_FOUND)return Read::Missing;
    return rc==ESP_OK&&n==sizeof(out)?Read::Ok:Read::Error;
}
bool write_record(const uint8_t (&record)[record_size]){
    nvs_handle_t h{};
    if(nvs_open(ns,NVS_READWRITE,&h)!=ESP_OK)return false;
    auto rc=nvs_set_blob(h,key,record,sizeof(record));
    if(rc==ESP_OK)rc=nvs_commit(h);
    nvs_close(h);return rc==ESP_OK;
}
#endif
bool nonzero(const uint8_t* data,size_t n){
    uint8_t bits=0;for(size_t i=0;i<n;++i)bits|=data[i];return bits!=0;
}
SmartLinkTrust load(SmartLinkBond* out=nullptr,bool* enabled=nullptr){
    if(enabled)*enabled=false;
    if(storage_blocked)return SmartLinkTrust::Unavailable;
    uint8_t record[record_size]{};
    const auto result=read_record(record);
    if(result==Read::Missing)return SmartLinkTrust::Empty;
    if(result!=Read::Ok||record[0]!=version||(record[1]!=0&&record[1]!=1&&record[1]!=3)||
       bool(record[1]&1)!=nonzero(record+2,32))return SmartLinkTrust::Unavailable;
    if(!record[1])return SmartLinkTrust::Empty;
    if(enabled)*enabled=(record[1]&2)!=0;
    if(out)memcpy(out->digest,record+2,sizeof(out->digest));
    return SmartLinkTrust::Trusted;
}
}

SmartLinkTrust smart_link_manager_trust(){
    cached=load(nullptr,&keep_connected);loaded=true;return cached;
}
bool smart_link_manager_enabled(){
    if(!loaded)smart_link_manager_trust();
    return keep_connected&&!storage_blocked&&cached==SmartLinkTrust::Trusted;
}
bool smart_link_manager_set_enabled(bool enabled){
    if(!enabled){keep_connected=false;smart_link_manager_yield();}
    SmartLinkBond bond{};
    if(load(&bond)!=SmartLinkTrust::Trusted){
        if(!enabled){storage_blocked=true;cached=SmartLinkTrust::Unavailable;}
        return false;
    }
    uint8_t record[record_size]={version,uint8_t(enabled?3:1)};
    memcpy(record+2,bond.digest,sizeof(bond.digest));
    if(!write_record(record)){
        storage_blocked=true;keep_connected=false;smart_link_manager_yield();
        cached=SmartLinkTrust::Unavailable;return false;
    }
    cached=SmartLinkTrust::Trusted;loaded=true;keep_connected=enabled;
    recovery_override=enabled;failures=0;retry_pending=false;return true;
}
bool smart_link_manager_wifi_yieldable(){
    return ble_smart_link_owned()&&!bluetooth_manager_manual_powered()&&
        !ble_scan_active()&&ble_stack_user_count()==1;
}
bool smart_link_manager_yield(){
    if(!smart_gatt_persistent())return true;
    reset_session();smart_gatt_stop();attempt_active=false;backoff(20000);
    status.state=smart_gatt_active()?SmartLinkState::Stopping:SmartLinkState::Paused;
    return !smart_gatt_active();
}
bool smart_link_manager_running(){return smart_link_manager_enabled()||smart_gatt_active();}
void smart_link_manager_stop_task(){
    if(smart_link_manager_enabled())smart_link_manager_set_enabled(false);
    smart_gatt_stop();reset_session();
}
const char* smart_link_state_name(SmartLinkState s){
    switch(s){
        case SmartLinkState::Disabled:return "Link disabled";
        case SmartLinkState::Waiting:return "Waiting for Bluetooth";
        case SmartLinkState::Advertising:return "Waiting for phone";
        case SmartLinkState::Securing:return "Securing link";
        case SmartLinkState::Negotiating:return "Negotiating link";
        case SmartLinkState::Online:return "Phone connected";
        case SmartLinkState::Backoff:return "Reconnecting";
        case SmartLinkState::Paused:return "Link paused";
        case SmartLinkState::Stopping:return "Stopping link";
        default:return "Trust storage unavailable";
    }
}
SmartLinkStatus smart_link_manager_status(){
    auto s=status;s.enabled=smart_link_manager_enabled();
    if(!s.enabled)s.state=storage_blocked||cached==SmartLinkTrust::Unavailable?SmartLinkState::StorageError:SmartLinkState::Disabled;
    s.retry_ms=retry_pending&&int32_t(retry_at-millis())>0?retry_at-millis():0;
    return s;
}
uint32_t smart_link_manager_session(){
    return online&&smart_gatt_persistent()&&smart_link_manager_enabled()&&
        smart_gatt_link_handle(probe_generation)!=0xffff?probe_generation:0;
}
bool smart_link_manager_frame_pending(uint32_t token){return online&&token&&token==probe_generation&&smart_gatt_frame_pending();}
bool smart_link_manager_can_send(uint32_t token){return token&&token==smart_link_manager_session()&&smart_link_can_send(token);}
bool smart_link_manager_send(uint32_t token,const uint8_t* data,size_t size){
    const bool ok=token&&token==smart_link_manager_session()&&smart_link_send(token,data,size)==SmartLinkIo::Accepted;
    if(ok&&power_token)ble_link_activity(power_token,BleTraffic::Transfer);
    return ok;
}
bool smart_link_manager_receive(uint32_t token,smart_link::Frame& out){
    const bool ok=token&&token==smart_link_manager_session()&&smart_link_receive(token,out)==SmartLinkIo::Accepted;
    if(ok&&power_token)ble_link_activity(power_token,BleTraffic::Transfer);
    return ok;
}
void smart_link_manager_tick(bool allow_setup,bool setup_visible){
    // UI requests can yield synchronously. Workers only publish a flag.
    static bool registered=false;
    if(!registered){radio_set_ble_yield_hook(request_wifi_yield);registered=true;}
    const bool enabled=smart_link_manager_enabled();
    const bool can_run=enabled&&(!boot_recovery_active()||recovery_override)&&
        radio_mode_allows(RadioKind::Bluetooth)&&radio_mode(RadioKind::Wifi)!=RadioMode::On&&
        WiFi.getMode()==WIFI_OFF&&!radio_job_busy()&&radio_session_active()==RadioSession::None&&
        !radio_manager_stats().suspended&&!radio_control_driver_busy()&&!setup_visible;
    if(wifi_yield.exchange(false)&&smart_link_manager_wifi_yieldable()){smart_link_manager_yield();backoff(20000);}
    if(smart_gatt_active()&&!smart_gatt_persistent()){
        smart_gatt_tick(allow_setup);status.state=SmartLinkState::Paused;return;
    }
    if(smart_gatt_persistent()){
        if(!can_run)smart_link_manager_yield();
        smart_gatt_tick(can_run);
        if(smart_gatt_persistent()){
            const auto s=smart_gatt_snapshot();
            status.state=s.state==SmartGattState::Stopping?SmartLinkState::Stopping:
                s.state==SmartGattState::Advertising?SmartLinkState::Advertising:
                s.state==SmartGattState::Securing?SmartLinkState::Securing:SmartLinkState::Negotiating;
            const auto h=smart_gatt_link_handle(s.generation);
            if(h==0xffff)return;
            if(probe_generation!=s.generation){reset_session();probe_generation=s.generation;probe_at=millis();}
            if(!online){
                if(uint32_t(millis()-probe_at)>=10000){smart_gatt_stop();failed_attempt();return;}
                if(!probe_sent){
                    if(smart_link_send(s.generation,smart_link::session_probe,sizeof(smart_link::session_probe))==SmartLinkIo::Accepted)probe_sent=true;
                    return;
                }
                smart_link::Frame reply{};
                auto r=smart_link_receive(s.generation,reply);
                if(r==SmartLinkIo::Accepted){
                    if(reply.id!=1||reply.length!=sizeof(smart_link::session_reply)||memcmp(reply.bytes,smart_link::session_reply,reply.length)){
                        smart_gatt_stop();failed_attempt();return;
                    }
                    online=true;failures=0;retry_pending=false;
                    if(ever_online)++status.reconnects;
                    ever_online=true;
                }else return;
            }
            status.state=SmartLinkState::Online;status.generation=s.generation;
            status.transport=s.diagnostics.transport.selected;
            status.features=s.diagnostics.transport.features;status.frame_limit=s.diagnostics.transport.frame_limit;
            if(!ble_link_matches(power_token))power_token=ble_link_attach(h);
            const bool coc=status.transport==smart_link::Transport::Coc;
            const auto rx=coc?s.diagnostics.coc.rx_bytes:s.diagnostics.transport.rx_bytes;
            const auto tx=coc?s.diagnostics.coc.tx_bytes:s.diagnostics.transport.tx_bytes;
            const bool transfer=smart_gatt_transfer_busy()||rx!=last_rx||tx!=last_tx;
            last_rx=rx;last_tx=tx;
            if(power_token)ble_link_activity(power_token,transfer?BleTraffic::Transfer:BleTraffic::Idle);
            status.interval=ble_link_stats().applied;return;
        }
    }
    if(attempt_active)failed_attempt();
    if(!enabled){status.state=SmartLinkState::Disabled;return;}
    if(!can_run){status.state=SmartLinkState::Paused;return;}
    if(retry_pending&&int32_t(millis()-retry_at)<0){status.state=SmartLinkState::Backoff;return;}
    if(bluetooth_manager_exclusive_active()||ble_stack_user_count()){
        status.state=SmartLinkState::Waiting;return;
    }
    retry_pending=false;++status.attempts;attempt_active=true;
    if(smart_gatt_start_managed(SmartGattPurpose::Persistent))status.state=SmartLinkState::Advertising;
    else {if(!smart_gatt_active())failed_attempt();status.state=SmartLinkState::Backoff;}
}
bool smart_link_manager_enroll(){
    return !smart_gatt_active()&&load()==SmartLinkTrust::Empty&&
        smart_gatt_start_managed(SmartGattPurpose::Enroll);
}
bool smart_link_manager_connect(){
    return smart_link_manager_yield()&&!smart_gatt_active()&&load()==SmartLinkTrust::Trusted&&
        smart_gatt_start_managed(SmartGattPurpose::TrustedTest);
}
bool smart_link_trust_matches(const SmartLinkBond& bond,bool require_enabled){
    SmartLinkBond stored{};bool enabled=false;
    if(load(&stored,&enabled)!=SmartLinkTrust::Trusted||(require_enabled&&!enabled))return false;
    uint8_t difference=0;
    for(size_t i=0;i<sizeof(bond.digest);++i)difference|=stored.digest[i]^bond.digest[i];
    return difference==0;
}
bool smart_link_trust_save_verified(const SmartLinkBond& bond){
    if(load()!=SmartLinkTrust::Empty||!nonzero(bond.digest,sizeof(bond.digest)))return false;
    uint8_t record[record_size]={version,1};
    memcpy(record+2,bond.digest,sizeof(bond.digest));
    if(write_record(record)){loaded=false;return true;}
    storage_blocked=true;return false;
}
bool smart_link_manager_forget(){
    // Stop authorization first, including when native teardown needs retry.
    // This removes only our app trust, not keys shared with other BLE tools.
    keep_connected=false;smart_link_manager_yield();reset_session();
    if(smart_gatt_active())smart_gatt_stop();
    const uint8_t tombstone[record_size]={version,0};
    storage_blocked=!write_record(tombstone);loaded=false;
    return !storage_blocked;
}
#ifdef TWATCH_SIMULATOR
void smart_link_manager_sim_fail_storage(bool read,bool write){fail_read=read;fail_write=write;loaded=false;}
void smart_link_manager_sim_reload(){
    if(smart_gatt_active())return;
    reset_session();loaded=keep_connected=recovery_override=storage_blocked=false;
    retry_pending=attempt_active=ever_online=false;failures=0;status={};
    wifi_yield=false;
}
void smart_link_manager_sim_corrupt(){
    Preferences prefs;if(prefs.begin(ns,false)){
        const uint8_t malformed[]={99,1};prefs.putBytes(key,malformed,sizeof(malformed));prefs.end();
    }
    storage_blocked=false;loaded=false;
}
#endif
