#include "radio_manager.h"
#include "wifi_manager.h"
#include "wifi_creds.h"
#include "vault_manager.h"
#include "memory_manager.h"
#include <new>
#include "encryption_manager.h"
#include <WiFi.h>
#include <Preferences.h>
#include <cstring>

namespace {
constexpr char ns[]="wifinet";
bool legacy_get(char* ssid,size_t ssid_sz,char* pass,size_t pass_sz){
    if(!ssid||!pass||!ssid_sz||!pass_sz)return false;
    ssid[0]=pass[0]=0;Preferences p;if(!p.begin(ns,true))return false;
    String s=p.getString("ssid",""),pw=p.getString("pass","");p.end();
    if(!s.length()||s.length()>=ssid_sz||pw.length()>=pass_sz)return false;
    strcpy(ssid,s.c_str());strcpy(pass,pw.c_str());return true;
}
bool credential(const char* wanted,char* ssid,size_t ssid_sz,char* pass,size_t pass_sz){
    if(!ssid||!pass||!ssid_sz||!pass_sz)return false;
    ssid[0]=pass[0]=0;
    if(!vault::configured()){
        if(!legacy_get(ssid,ssid_sz,pass,pass_sz))return false;
        if(wanted&&strcmp(wanted,ssid)){encryption::clear(pass,pass_sz);ssid[0]=0;return false;}
        return true;
    }
    auto* record=static_cast<vault::Record*>(tw_memory::allocate(MemoryOwner::Vault,sizeof(vault::Record)));
    if(!record)return false;
    new(record) vault::Record{};
    char reference[vault::reference_size];
    auto rc=wanted?(vault::make_reference("wifi","ssid",wanted,reference)?vault::get(ToolId::Wifi,reference,*record):vault::Result::Invalid):
        vault::get_preferred(ToolId::Wifi,"wifi-ssid-",vault::Kind::Wifi,*record);
    bool ok=rc==vault::Result::Ok&&record->kind==vault::Kind::Wifi&&(!wanted||!strcmp(wanted,record->title))&&strlen(record->title)<ssid_sz&&strlen(record->secret)<pass_sz;
    if(ok){strcpy(ssid,record->title);strcpy(pass,record->secret);}
    encryption::clear(record,sizeof(*record));tw_memory::release(MemoryOwner::Vault,record,sizeof(*record));return ok;
}
}
bool wifi_creds_get(char* ssid,size_t ssid_sz,char* pass,size_t pass_sz){
    if(vault::configured()){if(ssid&&ssid_sz)ssid[0]=0;if(pass&&pass_sz)encryption::clear(pass,pass_sz);return false;}
    return legacy_get(ssid,ssid_sz,pass,pass_sz);
}
bool wifi_creds_preferred_for_manager(char* ssid,size_t ssid_sz,char* pass,size_t pass_sz){return credential(nullptr,ssid,ssid_sz,pass,pass_sz);}
void wifi_creds_save(const char* ssid,const char* pass){
    if(!ssid||!ssid[0])return;
    // New connections after Vault setup are session-only unless provisioned
    // through the unlocked Vault UI. Never fall back to plaintext NVS.
    if(vault::configured())return;
    Preferences p;if(!p.begin(ns,false))return;
    p.putString("ssid",ssid);p.putString("pass",pass?pass:"");p.end();
}
bool wifi_creds_pass_for(const char* ssid,char* pass,size_t pass_sz){
    char name[33];return credential(ssid,name,sizeof(name),pass,pass_sz);
}
bool wifi_creds_legacy_available(){
    Preferences p;if(!p.begin(ns,true))return false;bool yes=p.isKey("ssid");p.end();return yes;
}
bool wifi_creds_migrate_to_vault(){
    if(!vault::configured()||vault::state()!=vault::State::Unlocked)return false;
    char name[33]{},pass[64]{};
    if(!legacy_get(name,sizeof(name),pass,sizeof(pass)))return !wifi_creds_legacy_available();
    auto rc=vault::wifi_save(name,pass,false);encryption::clear(pass,sizeof(pass));
    if(rc!=vault::Result::Ok)return false;
    // The manager has read back/authenticated the new index before publishing.
    Preferences p;if(!p.begin(ns,false))return false;
    bool ok=(!p.isKey("pass")||p.remove("pass"))&&(!p.isKey("ssid")||p.remove("ssid"));p.end();return ok;
}
bool wifi_creds_autoconnect_enabled(){
    Preferences p;if(!p.begin(ns,true))return false;bool on=p.getBool("auto",false);p.end();return on;
}
bool wifi_creds_set_autoconnect(bool on,bool disconnect){
    Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putBool("auto",on)!=0;p.end();if(!ok)return false;
    wifi_manager_cancel_idle_retry();
    if(!on)WiFi.setAutoReconnect(false);
    else if(wifi_manager_connected() && !(vault::configured() && vault::state()==vault::State::Locked))
        WiFi.setAutoReconnect(true);
    if(disconnect&&!on&&!radio_job_busy()){
        if(radio_mode(RadioKind::Wifi)==RadioMode::Auto&&radio_session_active()==RadioSession::None)wifi_manager_set_powered(false);
        else WiFi.disconnect(false);
    }
    return true;
}
bool wifi_creds_autoconnect(){
    if(!wifi_creds_autoconnect_enabled())return false;
    if(vault::configured()&&vault::state()==vault::State::Locked)return false;
    if(WiFi.status()==WL_CONNECTED)return true;
    char ssid[33]{},pass[64]{};
    bool ok=credential(nullptr,ssid,sizeof(ssid),pass,sizeof(pass))&&wifi_manager_connect(ssid,pass,false);
    encryption::clear(pass,sizeof(pass));
    if(ok)WiFi.setAutoReconnect(true);return ok;
}
