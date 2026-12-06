#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/vault_manager.h"
#include "../../src/memory_manager.h"
#include "../../src/encryption_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/wifi_creds.h"
#include <SD.h>
#include <Preferences.h>
#include <lvgl.h>
#include <cassert>
#include <cstring>
#include <string>
#include <cstdio>

using namespace vault;
static constexpr char phrase[]="a strong test passphrase";
static void reboot(){vault::init();}
static void expect_state(State s){assert(state()==s);}
static bool collect(void* dest,const uint8_t* p,size_t n){static_cast<std::string*>(dest)->append(reinterpret_cast<const char*>(p),n);return true;}
int main(){
    lv_init();sim::hardware.sd_ready=true;storage_init(true);assert(encryption::init());
    reboot();assert(!configured());expect_state(State::PermittedLock);
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0&&tw_memory::stats(MemoryOwner::VaultAudit).bytes==0);
    assert(create("short")==Result::Invalid);
    wifi_creds_save("legacy","old secret password");
    assert(wifi_creds_legacy_available());
    assert(create(phrase)==Result::Ok);expect_state(State::Unlocked);
    assert(wifi_creds_migrate_to_vault()&&!wifi_creds_legacy_available());
    Record record{};record.kind=Kind::Credential;strcpy(record.title,"Private Title");strcpy(record.secret,"never plaintext secret");
    char personal[id_size],permitted[id_size],fileid[id_size];
    Grants none{},allow{};strcpy(allow.refs[0],"WiFi");strcpy(allow.refs[1],"Time");strcpy(allow.refs[2],"Task Mgr");
    assert(add(record,none,personal)==Result::Ok);
    strcpy(record.title,"Permitted Record");strcpy(record.secret,"permitted secret");
    assert(add(record,allow,permitted)==Result::Ok);
    Grants renamed{};assert(get_grants(permitted,renamed)==Result::Ok&&!strcmp(renamed.refs[1],"Time Tools")&&!strcmp(renamed.refs[2],"Task Manager"));
    Record out{};
    assert(get(ToolId::Mic,personal,out)==Result::Ok&&!strcmp(out.secret,"never plaintext secret"));
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0);
    assert(tw_memory::stats(MemoryOwner::VaultAudit).bytes==32*sizeof(Audit));
    sim_heap_mock::fail_psram=true;
    assert(get(ToolId::Mic,personal,out)==Result::Limit&&!out.secret[0]);
    sim_heap_mock::fail_psram=false;
    assert(get(ToolId::Mic,personal,out)==Result::Ok);
    Audit latest{};assert(audit(&latest,1)==1&&!strcmp(latest.id,personal));
    assert(get(static_cast<ToolId>(999),personal,out)==Result::Denied&&!out.secret[0]);
    auto f=SD.open("/input.txt",FILE_WRITE);assert(f.print("file secret")==11);f.close();
    assert(import_file("/input.txt","Hidden file",allow,fileid)==Result::Ok);
    assert(backup("portable")==Result::Ok);
    assert(backup("portable")==Result::Exists);
    assert(export_file(fileid,"/export.txt")==Result::Ok);
    assert(*sim_sd_files["/export.txt"]=="file secret");
    // No record titles or secrets in Vault ciphertext, index or backup.
    for(auto& file:sim_sd_files)if(file.first.compare(0,6,"/Vault")==0){
        assert(file.second->find("Private Title")==std::string::npos);
        assert(file.second->find("never plaintext secret")==std::string::npos);
        assert(file.second->find("file secret")==std::string::npos);
        assert(file.second->find("old secret password")==std::string::npos);
    }
    auto_lock();expect_state(State::PermittedLock);
    assert(get(ToolId::Wifi,permitted,out)==Result::Ok&&!strcmp(out.secret,"permitted secret"));
    assert(get(ToolId::Time,permitted,out)==Result::Ok);
    assert(get(ToolId::TaskManager,permitted,out)==Result::Ok);
    assert(get(ToolId::Mic,permitted,out)==Result::Denied&&!out.secret[0]);
    assert(get(ToolId::Wifi,personal,out)==Result::Denied&&!out.secret[0]);
    assert(read_user(permitted,out)==Result::Locked&&!out.secret[0]);
    std::string content;assert(read_file(ToolId::Wifi,fileid,collect,&content)==Result::Ok&&content=="file secret");
    assert(read_file(ToolId::Mic,fileid,collect,&content)==Result::Denied);
    char password[64]{};assert(wifi_creds_pass_for("legacy",password,sizeof(password))&&!strcmp(password,"old secret password"));
    char ssid[33];assert(!wifi_creds_get(ssid,sizeof(ssid),password,sizeof(password))&&!password[0]);
    reboot();expect_state(State::PermittedLock);assert(get(ToolId::Wifi,permitted,out)==Result::Ok);
    assert(set_locked()==Result::Ok);expect_state(State::Locked);reboot();expect_state(State::Locked);
    assert(get(ToolId::Wifi,permitted,out)==Result::Locked);
    auto_lock();expect_state(State::Locked);
    assert(unlock("incorrect master phrase")==Result::Authentication);expect_state(State::Locked);
    assert(unlock(phrase)==Result::Ok);expect_state(State::Unlocked);
    assert(get(ToolId::Mic,personal,out)==Result::Ok);
    // Revocation and authenticated rollback protection.
    Preferences pref;assert(pref.begin("vault_v1",true));std::string old_anchor=pref.getString("anchor","").c_str();pref.end();
    auto old_path=std::string("/Vault/index")+old_anchor[0]+".tenc";
    std::string old_index=*sim_sd_files[old_path];
    assert(set_grants(permitted,none)==Result::Ok);auto_lock();
    assert(get(ToolId::Wifi,permitted,out)==Result::Denied);
    assert(pref.begin("vault_v1",true));std::string new_anchor=pref.getString("anchor","").c_str();pref.end();
    auto new_path=std::string("/Vault/index")+new_anchor[0]+".tenc";
    std::string new_index=*sim_sd_files[new_path];*sim_sd_files[new_path]=old_index;
    assert(get(ToolId::Wifi,permitted,out)==Result::Authentication);*sim_sd_files[new_path]=new_index;
    assert(get(ToolId::Wifi,permitted,out)==Result::Denied);
    (*sim_sd_files[new_path]).back()^=1;
    assert(get(ToolId::Wifi,permitted,out)==Result::Authentication&&!out.secret[0]);
    *sim_sd_files[new_path]=new_index;
    assert(unlock(phrase)==Result::Ok);
    Entry entries[max_records];size_t count=0;assert(list(entries,max_records,count)==Result::Ok&&count==4);
    assert(update(personal,record)==Result::Ok);assert(read_user(personal,out)==Result::Ok&&!strcmp(out.title,"Permitted Record"));
    assert(vault::remove(personal)==Result::Ok);assert(read_user(personal,out)==Result::Missing);
    // Missing media must never expose credentials or silently fall back.
    storage_media_removed();assert(get(ToolId::Wifi,fileid,out)==Result::Io);storage_media_inserted();
    const auto old_epoch=session_epoch();auto_lock();assert(unlock(phrase,old_epoch)==Result::Locked);
    // Simulate a NEW watch with portable backup, not destructive live restore.
    assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
    for(auto it=sim_sd_files.begin();it!=sim_sd_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_sd_files.erase(it);else ++it;
    reboot();assert(!configured());assert(restore("portable","wrong master phrase")==Result::Authentication);
    assert(restore("portable",phrase)==Result::Ok);expect_state(State::Unlocked);
    assert(read_user(personal,out)==Result::Ok&&!strcmp(out.secret,"never plaintext secret"));
    auto_lock();assert(get(ToolId::Wifi,permitted,out)==Result::Denied); // reapprove on new watch
    assert(unlock(phrase)==Result::Ok);assert(set_grants(permitted,allow)==Result::Ok);auto_lock();
    assert(get(ToolId::Wifi,permitted,out)==Result::Ok);
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0);
    // The index is loaded once; streamed readback never creates a second index.
    assert(tw_memory::stats(MemoryOwner::Vault).peak<24000);
    puts("Vault storage, persistent states, grants, rollback, migration, files and portable restore: PASS");
}
