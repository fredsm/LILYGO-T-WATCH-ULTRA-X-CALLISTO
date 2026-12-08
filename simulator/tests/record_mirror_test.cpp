#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/record_mirror.h"
#include "../../src/idwallet.h"
#include "../../src/vault_manager.h"
#include "../../src/encryption_manager.h"
#include <Preferences.h>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <lvgl.h>
int main(){
    lv_init();sim::hardware.sd_ready=false;storage_init(false);assert(encryption::init());
    vault::init();idwallet::init_storage();
    assert(vault::create("123456")==vault::Result::Ok);
    vault::Record r{};r.kind=vault::Kind::Credential;strcpy(r.title,"test");strcpy(r.secret,"secret");
    vault::Grants g{};strcpy(g.refs[0],"WiFi");char id[vault::id_size]{};
    assert(vault::add(r,g,id,"wifi-test-credential")==vault::Result::Ok);
    idwallet::Card card;card.entry.name="Test card";card.entry.sensitive=true;card.number="12345678";
    assert(idwallet::save(card,false));auto card_id=card.entry.id;
    const auto cardfile="/IDWallet/cards/"+card_id+".csv";
    assert(sim_ffat_files.count(cardfile)&&!sim_sd_files.count(cardfile));
    assert(record_mirror::flash_contains_records());
    // Attach SD only after both databases are created.
    sim::hardware.sd_ready=true;storage_media_inserted();
    auto secret=SD.open("/test.txt",FILE_WRITE);assert(secret.print("attachment")==10);secret.close();
    char fileid[vault::id_size]{};assert(vault::import_file("/test.txt","file",g,fileid)==vault::Result::Ok);
    assert(record_mirror::vault_store().request());assert(record_mirror::wallet_store().request());
    assert(*sim_ffat_files.at(cardfile)==*sim_sd_files.at(cardfile));
    // Reboot and remove SD. Permitted credentials and both CRUD paths still work.
    sim::hardware.sd_ready=false;storage_media_removed();vault::init();
    assert(vault::get(ToolId::Wifi,id,r)==vault::Result::Ok&&!strcmp(r.secret,"secret"));
    assert(vault::unlock("123456")==vault::Result::Ok);
    assert(vault::change_passphrase("123456","654321")==vault::Result::Ok);
    assert(vault::remove(id)==vault::Result::Ok);
    idwallet::Card got;assert(!idwallet::read(card.entry,got,false));assert(idwallet::read(card.entry,got,true)&&got.number=="12345678");
    assert(idwallet::remove(card.entry,true));
    idwallet::Card next;next.entry.name="Replacement card";next.number="654321";assert(idwallet::save(next,false));
    // New blank SD gets complete mirror, including encrypted attachment.
    sim_sd_files.clear();sim_sd_dirs.clear();sim::hardware.sd_ready=true;storage_media_inserted();
    assert(record_mirror::vault_store().request());assert(record_mirror::wallet_store().request());
    assert(sim_sd_files.count("/Vault/.mirror-owner")&&sim_sd_files.count("/IDWallet/.mirror-owner"));
    assert(*sim_sd_files.at("/IDWallet/index.csv")==*sim_ffat_files.at("/IDWallet/index.csv"));
    assert(vault::export_file(fileid,"/export.txt")==vault::Result::Ok&&*sim_sd_files.at("/export.txt")=="attachment");
    assert(vault::backup("portable")==vault::Result::Ok);
    vault::init();assert(vault::unlock("123456")==vault::Result::Authentication);assert(vault::unlock("654321")==vault::Result::Ok);
    // Same-card delete must prune the mirror, never import old contents.
    assert(idwallet::remove(next.entry,false));assert(record_mirror::wallet_store().request());
    assert(!sim_sd_files.count("/IDWallet/cards/"+next.entry.id+".csv"));
    // An unrelated card with data is not overwritten automatically.
    sim_sd_files.clear();sim_sd_dirs.clear();sim_sd_files["/IDWallet/index.csv"]=std::make_shared<std::string>("other wallet");
    storage_media_removed();storage_media_inserted();
    assert(record_mirror::wallet_store().request());assert(*sim_sd_files.at("/IDWallet/index.csv")=="other wallet");
    // An initialized, missing index must not be rebuilt or restored from SD.
    sim_ffat_files.erase("/IDWallet/index.csv");
    std::vector<idwallet::Entry> list;assert(!idwallet::list(list));
    assert(record_mirror::wallet_store().request(true));
    assert(!sim_ffat_files.count("/IDWallet/index.csv"));
    assert(*sim_sd_files.at("/IDWallet/index.csv")=="other wallet");
    puts("Flash-only Vault and wallet, offline CRUD, SD mirrors, and conflict checks passed");
}
