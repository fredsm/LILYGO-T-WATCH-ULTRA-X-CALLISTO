#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/vault_manager.h"
#include "../../src/memory_manager.h"
#include "../../src/encryption_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/wifi_creds.h"
#include "../../src/wifi_manager.h"
#include <WiFi.h>
#include <SD.h>
#include <FFat.h>
#include <Preferences.h>
#include <lvgl.h>
#include <cassert>
#include <cstring>
#include <string>
#include <cstdio>
#include <vector>

using namespace vault;
static constexpr char phrase[]="a strong test passphrase";
static void reboot(){vault::init();}
static void expect_state(State s){assert(state()==s);}
static bool collect(void* dest,const uint8_t* p,size_t n){static_cast<std::string*>(dest)->append(reinterpret_cast<const char*>(p),n);return true;}
// Simulate the exact pre-reference on-disk format using authenticated data.
static void downgrade_index(const std::string& path,encryption::KeyView key){
    auto& cipher=*(path.compare(0,7,"/Vault/")==0?sim_ffat_files:sim_sd_files)[path];std::vector<uint8_t> plain(12210+max_records*reference_size);size_t n=0;
    assert(encryption::decrypt(key,reinterpret_cast<const uint8_t*>(cipher.data()),cipher.size(),plain.data(),plain.size(),n)==encryption::Result::Ok&&n==plain.size());
    memcpy(plain.data(),"TVAULT1",8);plain.resize(12210);
    std::vector<uint8_t> encrypted(encryption::encrypted_size(plain.size()));
    assert(encryption::encrypt(key,plain.data(),plain.size(),encrypted.data(),encrypted.size(),n)==encryption::Result::Ok);
    cipher.assign(reinterpret_cast<const char*>(encrypted.data()),n);
}
int main(){
    lv_init();sim::hardware.sd_ready=true;storage_init(true);assert(encryption::init());
    reboot();assert(!configured());expect_state(State::PermittedLock);
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0&&tw_memory::stats(MemoryOwner::VaultAudit).bytes==0);
    assert(create("short")==Result::Invalid);
    wifi_creds_save("legacy","old secret password");
    assert(wifi_creds_legacy_available());
    assert(create(phrase)==Result::Ok);expect_state(State::Unlocked);
    // A tool may provision only a missing record with its own grant. A
    // duplicate must never replace credentials or change the original ACL.
    {Record request{};request.kind=Kind::Credential;strcpy(request.title,"Test Panel");strcpy(request.user,"user");strcpy(request.secret,"test-only-password");
     char id[id_size]{},duplicate[id_size]{};assert(provision(ToolId::Panel,request,id,"panel-auth-provisiontest")==Result::Ok);
     strcpy(request.secret,"another-password");assert(provision(ToolId::Gps,request,duplicate,"panel-auth-provisiontest")==Result::Exists&&!duplicate[0]);
     Grants g{};assert(get_grants(id,g)==Result::Ok&&!strcmp(g.refs[0],"Panel")&&!g.refs[1][0]);
     auto_lock();assert(provision(ToolId::Panel,request,duplicate,"panel-auth-newtest")==Result::Locked);
     Record existing{};assert(get(ToolId::Panel,id,existing)==Result::Ok&&!strcmp(existing.secret,"test-only-password"));
     assert(get(ToolId::Gps,id,existing)==Result::Denied);assert(unlock(phrase)==Result::Ok);assert(vault::remove(id)==Result::Ok);}
    assert(wifi_creds_migrate_to_vault()&&!wifi_creds_legacy_available());
    // Legacy authenticated index is usable before admin unlock, then upgraded.
    Preferences oldpref;assert(oldpref.begin("vault_v1",true));std::string slot=oldpref.getString("anchor","").c_str();
    uint8_t device[16];assert(oldpref.getBytes("device",device,sizeof(device))==sizeof(device));oldpref.end();
    downgrade_index(std::string("/Vault/index")+slot[0]+".tenc",{encryption::KeyMode::Raw,device,sizeof(device)});
    auto_lock();char legacy_password[64];assert(wifi_creds_pass_for("legacy",legacy_password,sizeof(legacy_password)));
    assert(unlock(phrase)==Result::Ok);
    Entry migrated[max_records];size_t migrated_count=0;assert(list(migrated,max_records,migrated_count)==Result::Ok&&migrated_count==1&&!strcmp(migrated[0].reference,"wifi-ssid-legacy"));
    char ref[reference_size];assert(make_reference("wifi","ssid","Home WiFi% /",ref)&&!strcmp(ref,"wifi-ssid-Home%20WiFi%25%20%2F"));
    Record wifi{};wifi.kind=Kind::Wifi;strcpy(wifi.title,"Home WiFi% /");strcpy(wifi.secret,"new password");Grants wifi_grant{};strcpy(wifi_grant.refs[0],"WiFi");
    char wifiid[id_size];assert(add(wifi,wifi_grant,wifiid)==Result::Ok);
    assert(add(wifi,wifi_grant,nullptr)==Result::Exists);
    assert(wifi_save(wifi.title,"different password",false)==Result::Exists);
    assert(wifi_save(wifi.title,wifi.secret,false)==Result::Ok);
    char provisioned[id_size]{};assert(provision(ToolId::Wifi,wifi,provisioned,nullptr)==Result::Exists&&!provisioned[0]);
    Record check{};assert(get(ToolId::Wifi,ref,check)==Result::Ok&&!strcmp(check.secret,"new password"));
    assert(get(ToolId::Wifi,"wifi-ssid-home%20WiFi%25%20%2F",check)==Result::Missing);
    auto_lock();assert(get(ToolId::Mic,ref,check)==Result::Denied);
    assert(get_preferred(ToolId::Wifi,"wifi-ssid-",Kind::Wifi,check)==Result::Ok&&!strcmp(check.title,"legacy"));
    assert(wifi_creds_pass_for("Home WiFi% /",legacy_password,sizeof(legacy_password))&&!strcmp(legacy_password,"new password"));
    assert(unlock(phrase)==Result::Ok);assert(vault::remove(wifiid)==Result::Ok);
    // SDK header grants are destination/identity/header bound, even when unlocked.
    Record api{};api.kind=Kind::Api;strcpy(api.title,"CF-Access-Client-Secret");strcpy(api.user,"example.test/main");
    strcpy(api.detail,"https://watch.webtoweb.net");strcpy(api.secret,"test-token");
    Grants sdk_grant{};strcpy(sdk_grant.refs[0],sdk_https_grant);
    char apiid[id_size],secret[513];assert(add(api,sdk_grant,apiid,"api-header-home-secret")==Result::Ok);
    auto header=[&](const char* package,const char* tool,const char* origin,const char* name){
        return get_http_header(package,tool,origin,name,"api-header-home-secret",secret);
    };
    assert(header("example.test","main","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Ok&&!strcmp(secret,"test-token"));
    assert(header("example.test","other","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Denied&&!secret[0]);
    assert(header("other.test","main","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Denied&&!secret[0]);
    assert(header("example.test","main","https://watch.webtoweb.net:444","CF-Access-Client-Secret")==Result::Denied&&!secret[0]);
    assert(header("example.test","main","https://evil.test","CF-Access-Client-Secret")==Result::Denied&&!secret[0]);
    assert(header("example.test","main","https://watch.webtoweb.net","Authorization")==Result::Denied&&!secret[0]);
    auto_lock();assert(header("example.test","main","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Ok);
    assert(set_locked()==Result::Ok);assert(header("example.test","main","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Locked&&!secret[0]);
    assert(unlock(phrase)==Result::Ok);assert(set_grants(apiid,Grants{})==Result::Ok);
    assert(header("example.test","main","https://watch.webtoweb.net","CF-Access-Client-Secret")==Result::Denied&&!secret[0]);
    assert(vault::remove(apiid)==Result::Ok);
    // Private release token is explicitly granted and repository-bound.
    const char* repo="fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO";
    char addon_ref[reference_size];assert(make_reference("addon","github",repo,addon_ref));
    Record gh{};gh.kind=Kind::Api;strcpy(gh.title,"CALLISTO add-ons");strcpy(gh.user,"Authorization");strcpy(gh.detail,repo);strcpy(gh.secret,"github_pat_test");
    Grants addon_grant{};strcpy(addon_grant.refs[0],addon_download_grant);char ghid[id_size];
    assert(add(gh,addon_grant,ghid,addon_ref)==Result::Ok);
    assert(get_addon_token(repo,secret)==Result::Ok&&!strcmp(secret,"github_pat_test"));
    assert(get_addon_token("fredsm/OTHER",secret)==Result::Missing&&!secret[0]);
    auto_lock();assert(get_addon_token(repo,secret)==Result::Ok);
    assert(set_locked()==Result::Ok);assert(get_addon_token(repo,secret)==Result::Locked&&!secret[0]);
    assert(unlock(phrase)==Result::Ok);assert(set_grants(ghid,Grants{})==Result::Ok);
    assert(get_addon_token(repo,secret)==Result::Denied&&!secret[0]);
    assert(set_grants(ghid,addon_grant)==Result::Ok);strcpy(gh.detail,"fredsm/OTHER");
    assert(update(ghid,gh)==Result::Ok);assert(get_addon_token(repo,secret)==Result::Denied&&!secret[0]);
    assert(vault::remove(ghid)==Result::Ok);
    Record record{};record.kind=Kind::Credential;strcpy(record.title,"Private Title");strcpy(record.secret,"never plaintext secret");
    char personal[id_size],permitted[id_size],fileid[id_size];
    Grants none{},allow{};strcpy(allow.refs[0],"WiFi");strcpy(allow.refs[1],"Time");strcpy(allow.refs[2],"Task Mgr");
    assert(add(record,none,personal,"mic-profile-personal")==Result::Ok);
    strcpy(record.title,"Permitted Record");strcpy(record.secret,"permitted secret");
    assert(add(record,allow,permitted,"wifi-api-test")==Result::Ok);
    assert(add(record,allow,nullptr,"wifi-api-test")==Result::Exists);
    assert(add(record,allow,nullptr,"wifi-ssid-forbidden")==Result::Invalid);
    Grants renamed{};assert(get_grants(permitted,renamed)==Result::Ok&&!strcmp(renamed.refs[1],"Time Tools")&&!strcmp(renamed.refs[2],"Task Manager"));
    Record out{};
    assert(get(ToolId::Mic,"mic-profile-personal",out)==Result::Ok&&!strcmp(out.secret,"never plaintext secret"));
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0);
    assert(tw_memory::stats(MemoryOwner::VaultAudit).bytes==32*sizeof(Audit));
    sim_heap_mock::fail_psram=true;
    assert(get(ToolId::Mic,personal,out)==Result::Limit&&!out.secret[0]);
    sim_heap_mock::fail_psram=false;
    assert(get(ToolId::Mic,personal,out)==Result::Ok);
    Audit latest{};assert(audit(&latest,1)==1&&!strcmp(latest.id,personal));
    assert(get(static_cast<ToolId>(999),personal,out)==Result::Denied&&!out.secret[0]);
    auto f=SD.open("/input.txt",FILE_WRITE);assert(f.print("file secret")==11);f.close();
    assert(import_file("/input.txt","Hidden file",allow,fileid,"wifi-file-hidden")==Result::Ok);
    assert(backup("portable")==Result::Ok);
    assert(backup("portable")==Result::Exists);
    assert(backup("legacy-format")==Result::Ok);
    uint8_t master[16];size_t master_n=0;
    auto& wrapped=*sim_sd_files["/VaultBackups/legacy-format/master.tenc"];
    assert(encryption::decrypt({encryption::KeyMode::Passphrase,reinterpret_cast<const uint8_t*>(phrase),strlen(phrase)},reinterpret_cast<const uint8_t*>(wrapped.data()),wrapped.size(),master,sizeof(master),master_n)==encryption::Result::Ok&&master_n==16);
    downgrade_index("/VaultBackups/legacy-format/catalog.tenc",{encryption::KeyMode::Raw,master,sizeof(master)});
    encryption::clear(master,sizeof(master));
    assert(export_file(fileid,"/export.txt")==Result::Ok);
    assert(*sim_sd_files["/export.txt"]=="file secret");
    // No record titles or secrets in Vault ciphertext, index or backup.
    for(auto* fs:{&sim_sd_files,&sim_ffat_files})for(auto& file:*fs)if(file.first.compare(0,6,"/Vault")==0){
        assert(file.second->find("Private Title")==std::string::npos);
        assert(file.second->find("never plaintext secret")==std::string::npos);
        assert(file.second->find("file secret")==std::string::npos);
        assert(file.second->find("old secret password")==std::string::npos);
        assert(file.second->find("wifi-api-test")==std::string::npos);
        assert(file.second->find("wifi-ssid-legacy")==std::string::npos);
    }
    auto_lock();expect_state(State::PermittedLock);
    assert(get(ToolId::Wifi,permitted,out)==Result::Ok&&!strcmp(out.secret,"permitted secret"));
    assert(get(ToolId::Time,permitted,out)==Result::Ok);
    assert(get(ToolId::TaskManager,permitted,out)==Result::Ok);
    assert(get(ToolId::Mic,"wifi-api-test",out)==Result::Denied&&!out.secret[0]);
    assert(get(ToolId::Wifi,personal,out)==Result::Denied&&!out.secret[0]);
    assert(read_user(permitted,out)==Result::Locked&&!out.secret[0]);
    std::string content;assert(read_file(ToolId::Wifi,"wifi-file-hidden",collect,&content)==Result::Ok&&content=="file secret");
    assert(read_file(ToolId::Mic,"wifi-file-hidden",collect,&content)==Result::Denied);
    char password[64]{};assert(wifi_creds_pass_for("legacy",password,sizeof(password))&&!strcmp(password,"old secret password"));
    // Weather borrows the WiFi manager's preferred Vault credential, not
    // the legacy generic password API; power is restored after the request.
    WifiTemporaryLease lease;
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    assert(!wifi_manager_powered());
    assert(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::Connected);
    assert(wifi_manager_connected()&&WiFi.SSID()==String("legacy"));
    wifi_manager_close_temporary(lease);assert(!wifi_manager_powered()&&!radio_job_busy());
    assert(WiFi.mode(WIFI_STA));WiFi.begin("manual","session");
    assert(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::Connected);
    wifi_manager_close_temporary(lease);assert(wifi_manager_connected()&&WiFi.SSID()==String("manual"));
    WiFi.disconnect();WiFi.mode(WIFI_OFF);
    char ssid[33];assert(!wifi_creds_get(ssid,sizeof(ssid),password,sizeof(password))&&!password[0]);
    reboot();expect_state(State::PermittedLock);assert(get(ToolId::Wifi,permitted,out)==Result::Ok);
    assert(set_locked()==Result::Ok);expect_state(State::Locked);reboot();expect_state(State::Locked);
    assert(get(ToolId::Wifi,permitted,out)==Result::Locked);
    assert(wifi_manager_open_temporary(RadioJob::Weather,lease)==WifiTemporaryResult::NoCredentials&&!wifi_manager_powered()&&!radio_job_busy());
    auto_lock();expect_state(State::Locked);
    assert(unlock("incorrect master phrase")==Result::Authentication);expect_state(State::Locked);
    assert(unlock(phrase)==Result::Ok);expect_state(State::Unlocked);
    assert(get(ToolId::Mic,personal,out)==Result::Ok);
    // Revocation and authenticated rollback protection.
    Preferences pref;assert(pref.begin("vault_v1",true));std::string old_anchor=pref.getString("anchor","").c_str();pref.end();
    auto old_path=std::string("/Vault/index")+old_anchor[0]+".tenc";
    std::string old_index=*sim_ffat_files[old_path];
    assert(set_grants(permitted,none)==Result::Ok);auto_lock();
    assert(get(ToolId::Wifi,"wifi-api-test",out)==Result::Denied);
    assert(pref.begin("vault_v1",true));std::string new_anchor=pref.getString("anchor","").c_str();pref.end();
    auto new_path=std::string("/Vault/index")+new_anchor[0]+".tenc";
    std::string new_index=*sim_ffat_files[new_path];*sim_ffat_files[new_path]=old_index;
    assert(get(ToolId::Wifi,permitted,out)==Result::Authentication);*sim_ffat_files[new_path]=new_index;
    assert(get(ToolId::Wifi,"wifi-api-test",out)==Result::Denied);
    (*sim_ffat_files[new_path]).back()^=1;
    assert(get(ToolId::Wifi,permitted,out)==Result::Authentication&&!out.secret[0]);
    *sim_ffat_files[new_path]=new_index;
    assert(unlock(phrase)==Result::Ok);
    Entry entries[max_records];size_t count=0;assert(list(entries,max_records,count)==Result::Ok&&count==4);
    assert(update(personal,record)==Result::Ok);assert(read_user(personal,out)==Result::Ok&&!strcmp(out.title,"Permitted Record"));
    assert(get(ToolId::Mic,"mic-profile-personal",out)==Result::Ok);
    assert(update(personal,record,"mic-profile-renamed")==Result::Ok);
    assert(get(ToolId::Mic,"mic-profile-personal",out)==Result::Missing);
    assert(get(ToolId::Mic,"mic-profile-renamed",out)==Result::Ok&&get(ToolId::Mic,personal,out)==Result::Ok);
    assert(vault::remove(personal)==Result::Ok);assert(read_user(personal,out)==Result::Missing);
    // Flash records remain accessible with no SD; external exports do not.
    storage_media_removed();assert(get(ToolId::Wifi,fileid,out)==Result::Ok);storage_media_inserted();
    const auto old_epoch=session_epoch();auto_lock();assert(unlock(phrase,old_epoch)==Result::Locked);
    // Simulate a NEW watch with portable backup, not destructive live restore.
    assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
    for(auto it=sim_ffat_files.begin();it!=sim_ffat_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_ffat_files.erase(it);else ++it;
    reboot();assert(!configured());assert(restore("portable","wrong master phrase")==Result::Authentication);
    assert(restore("portable",phrase)==Result::Ok);expect_state(State::Unlocked);
    assert(read_user(personal,out,ref)==Result::Ok&&!strcmp(out.secret,"never plaintext secret")&&!strcmp(ref,"mic-profile-personal"));
    assert(get(ToolId::Wifi,"wifi-ssid-legacy",out)==Result::Ok);
    auto_lock();assert(get(ToolId::Wifi,"wifi-api-test",out)==Result::Denied); // reapprove on new watch
    assert(unlock(phrase)==Result::Ok);assert(set_grants(permitted,allow)==Result::Ok);auto_lock();
    assert(get(ToolId::Wifi,permitted,out)==Result::Ok);
    // Restore a v1 portable catalog: derive WiFi names without changing IDs.
    assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
    for(auto it=sim_ffat_files.begin();it!=sim_ffat_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_ffat_files.erase(it);else ++it;
    reboot();assert(!configured());assert(restore("legacy-format",phrase)==Result::Ok);
    assert(get(ToolId::Wifi,"wifi-ssid-legacy",out)==Result::Ok&&!strcmp(out.secret,"old secret password"));
    assert(get(ToolId::Mic,personal,out)==Result::Ok);
    assert(get(ToolId::Mic,"mic-profile-personal",out)==Result::Missing);
    assert(tw_memory::stats(MemoryOwner::Vault).bytes==0);
    // The index is loaded once; streamed readback never creates a second index.
    assert(tw_memory::stats(MemoryOwner::Vault).peak<24000);
    // A new Vault may use six numeric characters, including leading zeroes.
    // The older long-phrase archives above still use their original format.
    assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
    for(auto it=sim_ffat_files.begin();it!=sim_ffat_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_ffat_files.erase(it);else ++it;
    reboot();assert(!configured());
    assert(create("12345")==Result::Invalid);
    assert(create("073251")==Result::Ok);
    auto_lock();assert(unlock("07325")==Result::Invalid);
    assert(unlock("073252")==Result::Authentication);
    assert(unlock("073251")==Result::Ok);expect_state(State::Unlocked);
    assert(backup("numeric-six")==Result::Ok);
    assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
    for(auto it=sim_ffat_files.begin();it!=sim_ffat_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_ffat_files.erase(it);else ++it;
    reboot();assert(!configured());assert(restore("numeric-six","073251")==Result::Ok);
    expect_state(State::Unlocked);
    // Rotation changes only the passphrase-wrapped master, not record IDs,
    // grants, ciphertext or the existing portable backups.
    {
        Record sample{};sample.kind=Kind::Credential;strcpy(sample.title,"Rotation record");strcpy(sample.secret,"keep this secret");
        Grants grant{};strcpy(grant.refs[0],"WiFi");char id[id_size];
        assert(add(sample,grant,id,"wifi-rotation-test")==Result::Ok);
        assert(backup("before-rotation")==Result::Ok);
        const auto saved_backup=*sim_sd_files["/VaultBackups/before-rotation/master.tenc"];
        std::vector<std::pair<std::string,std::string>> blobs;
        for(const auto& f:sim_ffat_files)if(f.first.compare(0,7,"/Vault/")==0&&f.first!="/Vault/index0.tenc"&&f.first!="/Vault/index1.tenc")
            blobs.emplace_back(f.first,*f.second);
        auto read_anchor=[&](){assert(pref.begin("vault_v1",true));std::string a=pref.getString("anchor","").c_str();pref.end();return a;};
        const auto original_anchor=read_anchor();
        assert(change_passphrase("073250","008124")==Result::Authentication);
        assert(change_passphrase("073251","12345")==Result::Invalid);
        assert(change_passphrase("073251","073251")==Result::Invalid);
        assert(read_anchor()==original_anchor);
        const auto stale=session_epoch();auto_lock();
        assert(change_passphrase("073251","008124",stale)==Result::Locked);
        assert(unlock("073251")==Result::Ok);
        sim_ffat_fail_write=true;
        assert(change_passphrase("073251","008124")==Result::Io);
        assert(read_anchor()==original_anchor);
        reboot();assert(unlock("008124")==Result::Authentication);assert(unlock("073251")==Result::Ok);
        sim_preferences_fail_vault_anchor=true;
        assert(change_passphrase("073251","008124")==Result::Io);
        assert(read_anchor()==original_anchor);
        reboot();assert(unlock("008124")==Result::Authentication);assert(unlock("073251")==Result::Ok);
        assert(change_passphrase("073251","008124")==Result::Ok);
        assert(read_anchor()!=original_anchor);
        assert(*sim_sd_files["/VaultBackups/before-rotation/master.tenc"]==saved_backup);
        for(const auto& f:blobs)assert(*sim_ffat_files[f.first]==f.second);
        assert(read_user(id,out)==Result::Ok&&!strcmp(out.secret,"keep this secret"));
        assert(backup("after-rotation")==Result::Ok);
        reboot();assert(get(ToolId::Wifi,id,out)==Result::Ok&&!strcmp(out.secret,"keep this secret"));
        assert(unlock("073251")==Result::Authentication);
        assert(unlock("008124")==Result::Ok);
        Grants restored_grant{};assert(get_grants(id,restored_grant)==Result::Ok&&!strcmp(restored_grant.refs[0],"WiFi"));
        assert(read_user(id,out,ref)==Result::Ok&&!strcmp(ref,"wifi-rotation-test"));
        // A backup made after rotation uses the new passphrase.
        assert(pref.begin("vault_v1",false));pref.remove("anchor");pref.remove("device");pref.remove("full");pref.end();
        for(auto it=sim_ffat_files.begin();it!=sim_ffat_files.end();)if(it->first.compare(0,7,"/Vault/")==0)it=sim_ffat_files.erase(it);else ++it;
        reboot();assert(restore("after-rotation","073251")==Result::Authentication);
        assert(restore("after-rotation","008124")==Result::Ok);
        assert(read_user(id,out,ref)==Result::Ok&&!strcmp(ref,"wifi-rotation-test")&&!strcmp(out.secret,"keep this secret"));
    }
    puts("Vault storage, persistent states, grants, rollback, migration, files, portable restore and passphrase change: PASS");
}

