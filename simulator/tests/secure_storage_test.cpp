#ifdef NDEBUG
#undef NDEBUG
#endif
#include "secure_storage.h"
#include "waypoint_groups.h"
#include "track_format.h"
#include "memory_manager.h"
#include "encryption_sd.h"
#include "nfc_profiles.h"
#include "nfc_snapshot.h"
#include <Preferences.h>
#include "../../src/flash_preferences.h"
#include "storage_manager.h"
#include "tool_policy.h"
#include <SD.h>
#include <lvgl.h>
#include <cassert>
#include <cstring>
#include <ctime>
#include <string>

int main(){
    using namespace vault;
    using namespace secure_storage;
    lv_init();sim::hardware.sd_ready=true;storage_init(true);
    assert(encryption::init());vault::init();
    // An empty editor still offers Default, but a Maps collection has no
    // physical geometry to read until a native committed group exists.
    {auto* page=waypoints::allocate_page();assert(page);assert(waypoints::list(0,*page,false)==Result::Ok&&page->count==0);
     assert(waypoints::list(0,*page)==Result::Ok&&page->count==1&&!strcmp(page->names[0],"Default"));waypoints::release_page(page);}
    std::string out;const char* data="Private waypoint,35.1,-80.2\n";const char* ordinary="ordinary capture";
    // A fully locked, unconfigured Vault cannot impede ordinary reads/writes.
    assert(write(Dataset::Waypoints,data,strlen(data))==Result::Ok);
    {auto* page=waypoints::allocate_page();assert(page);assert(waypoints::list(0,*page,false)==Result::Ok&&page->count==0);waypoints::release_page(page);}
    assert(read(Dataset::Waypoints,out)==Result::Ok&&out==data);
    assert(*sim_sd_files[path(Dataset::Waypoints)]==data);
    assert(create("a test master passphrase")==Result::Ok);
    Record key{};key.kind=Kind::Key;strcpy(key.title,"GPS data key");
    Grants grants{};strcpy(grants.refs[0],"tool:gps/waypoints");strcpy(grants.refs[1],"SD Manager");
    char id[id_size]{},second[id_size]{};assert(add(key,grants,id,"gps-waypoints-main")==Result::Ok);
    strcpy(key.title,"A second key");assert(add(key,grants,second)==Result::Ok);
    assert(configure(Dataset::Waypoints,id)==Result::Ok);
    assert(configure(Dataset::NfcBefore,id)==Result::Ok);
    assert(configure(Dataset::NfcBefore,"")==Result::Ok);
    assert(read(Dataset::Waypoints,out)==Result::Ok&&out==data); // no migration
    auto_lock();
    assert(write(Dataset::Waypoints,data,strlen(data))==Result::Ok);
    assert(write(Dataset::NfcAfter,ordinary,strlen(ordinary))==Result::Ok);
    auto& protected_file=*sim_sd_files[path(Dataset::Waypoints)];
    assert(protected_file.find(data)==std::string::npos);
    assert(protected_file.compare(0,5,"TWENC")==0&&protected_file[5]==2);
    assert(read(Dataset::Waypoints,out)==Result::Ok&&out==data);
    assert(*sim_sd_files[path(Dataset::NfcAfter)]==ordinary);
    // The reference resolves to the same immutable key ID in the TENC header.
    struct Reader {const std::string* value;size_t offset=0;};
    auto reader=[](void* v,uint8_t* p,size_t n){auto& r=*static_cast<Reader*>(v);if(n>r.value->size()-r.offset)return false;memcpy(p,r.value->data()+r.offset,n);r.offset+=n;return true;};
    auto writer=[](void* v,const uint8_t* p,size_t n){static_cast<std::string*>(v)->append(reinterpret_cast<const char*>(p),n);return true;};
    Reader input{&protected_file};std::string decoded;
    assert(crypt_stream(ToolId::Sd,"gps-waypoints-main",false,protected_file.size(),reader,&input,writer,&decoded)==Result::Ok&&decoded==data);
    input.offset=0;decoded.clear();
    assert(crypt_stream(ToolId::Mic,"gps-waypoints-main",false,protected_file.size(),reader,&input,writer,&decoded)==Result::Denied&&decoded.empty());
    const std::string original=protected_file;
    assert(set_locked()==Result::Ok);
    assert(read(Dataset::Waypoints,out)==Result::Locked&&out.empty());
    assert(read(Dataset::NfcAfter,out)==Result::Ok&&out==ordinary);
    assert(write(Dataset::Waypoints,ordinary,strlen(ordinary))==Result::Locked);
    assert(protected_file==original);
    // Persistent state, header tamper, ciphertext tamper, downgrade attack.
    vault::init();assert(read(Dataset::Waypoints,out)==Result::Locked);
    assert(unlock("a test master passphrase")==Result::Ok);
    assert(configure(Dataset::Waypoints,"")==Result::Denied);
    assert(configure(Dataset::Waypoints,second)==Result::Denied);
    assert(vault::remove(id)==Result::Denied);
    protected_file[40]^=1;
    assert(read(Dataset::Waypoints,out)==Result::Authentication&&out.empty());
    protected_file=original;protected_file.back()^=1;
    assert(read(Dataset::Waypoints,out)==Result::Authentication&&out.empty());
    protected_file=ordinary;
    assert(read(Dataset::Waypoints,out)==Result::Authentication&&out.empty());
    assert(write(Dataset::Waypoints,ordinary,strlen(ordinary))==Result::Authentication);
    protected_file=original;
    Grants none{};assert(set_grants(id,none)==Result::Ok);auto_lock();
    assert(read(Dataset::Waypoints,out)==Result::Denied&&out.empty());
    assert(read(Dataset::NfcAfter,out)==Result::Ok&&out==ordinary);
    assert(unlock("a test master passphrase")==Result::Ok);
    assert(set_grants(id,grants)==Result::Ok);auto_lock();
    assert(write(Dataset::Waypoints,ordinary,strlen(ordinary))==Result::Ok);
    assert(read(Dataset::Waypoints,out)==Result::Ok&&out==ordinary);
    encryption::Result exported;
    assert(encryption::start_sd_vault_decryption(path(Dataset::Waypoints),"/exported.txt",storage_stats().media_generation));
    assert(encryption::poll_sd_conversion(exported)&&exported==encryption::Result::Ok);
    assert(*sim_sd_files["/exported.txt"]==ordinary);
    assert(set_locked()==Result::Ok);
    assert(encryption::start_sd_vault_decryption(path(Dataset::Waypoints),"/denied.txt",storage_stats().media_generation));
    assert(encryption::poll_sd_conversion(exported)&&exported==encryption::Result::Access&&!SD.exists("/denied.txt"));
    // Legacy storage remains an independent secure dataset; it is not imported into native groups.
    assert(unlock("a test master passphrase")==Result::Ok);auto_lock();
    assert(write(Dataset::Waypoints,data,strlen(data))==Result::Ok);
    const std::string legacy_ciphertext=*sim_sd_files[path(Dataset::Waypoints)];
    {auto* group=waypoints::allocate();assert(group&&waypoints::read("Default",*group)==Result::Ok&&group->count==0);waypoints::release(group);}
    // Native Default and named groups inherit the sealed key; a missing new file
    // is not a downgrade and legacy records are not silently migrated.
    assert(waypoints::add("Default","Private waypoint",35.1,-80.2,false)==Result::Ok);
    char default_path[128];assert(waypoints::path("Default",default_path,sizeof(default_path)));
    assert(SD.exists(default_path)&&sim_sd_files[default_path]->compare(0,5,"TWENC")==0);
    assert(waypoints::create("Protected group")==Result::Ok);
    const auto before_waypoint=std::time(nullptr);
    assert(waypoints::add("Protected group","001",35.1,-80.2,false)==Result::Ok);
    const auto after_waypoint=std::time(nullptr);
    char group_path[128];assert(waypoints::path("Protected group",group_path,sizeof(group_path)));
    auto stored_group=sim_sd_files.find(group_path);
    assert(stored_group!=sim_sd_files.end()&&stored_group->second&&stored_group->second->compare(0,5,"TWENC")==0);
    auto* group=waypoints::allocate();assert(group&&waypoints::read("Protected group",*group)==Result::Ok&&group->count==1);
    const auto protected_utc=group->points[0].utc;
    if(before_waypoint>=track_format::min_utc&&after_waypoint<track_format::max_utc)assert(protected_utc>=before_waypoint&&protected_utc<=after_waypoint);else assert(!protected_utc);
    waypoints::release(group);
    std::string old=std::string(group_path)+".secure-old",partial=std::string(group_path)+".secure-part";
    assert(SD.rename(group_path,old.c_str()));{auto f=SD.open(partial.c_str(),FILE_WRITE);assert(f);f.print("interrupted");f.close();}
    group=waypoints::allocate();assert(group&&waypoints::read("Protected group",*group)==Result::Ok&&group->count==1&&group->points[0].utc==protected_utc&&SD.exists(group_path)&&!SD.exists(old.c_str())&&!SD.exists(partial.c_str()));waypoints::release(group);
    assert(SD.exists(path(Dataset::Waypoints))&&*sim_sd_files[path(Dataset::Waypoints)]==legacy_ciphertext);
    // Page names are temporary, tracked PSRAM; never retain a permanent SRAM table.
    const auto page_before=tw_memory::stats(MemoryOwner::Maps).bytes;
    auto* page=waypoints::allocate_page();assert(page&&tw_memory::stats(MemoryOwner::Maps).bytes==page_before+sizeof(waypoints::Page));
    assert(waypoints::list(0,*page,false)==Result::Ok&&page->count==2&&!strcmp(page->names[0],"Default"));waypoints::release_page(page);
    assert(tw_memory::stats(MemoryOwner::Maps).bytes==page_before);
    sim_heap_mock::fail_psram=true;assert(!waypoints::allocate_page());sim_heap_mock::fail_psram=false;
    assert(tw_memory::stats(MemoryOwner::Maps).bytes==page_before);
    group=waypoints::allocate();assert(group&&waypoints::read("Default",*group)==Result::Ok&&group->count==1&&strcmp(group->points[0].name,"Private waypoint")==0);waypoints::release(group);
    assert(set_locked()==Result::Ok);
    assert(read_waypoint_group(group_path,out)==Result::Locked&&out.empty());
    // Internal saved profiles retain their existing plaintext format until
    // selective protection is enabled; readers have independent grants.
    assert(unlock("a test master passphrase")==Result::Ok);
    NfcProfile profile{};strcpy(profile.name,"Private card");strcpy(profile.payload,"Private NFC text");
    assert(nfc_profiles_load()&&nfc_profile_save(-1,profile)==0);
    FlashPreferences preferences;assert(preferences.begin("nfc_profiles",false));
    assert(preferences.getString("profiles","").length()>0);
    Grants nfc_grants{};strcpy(nfc_grants.refs[0],"tool:nfc/saved");
    strcpy(key.title,"NFC storage key");char nfc_id[id_size]{};
    assert(add(key,nfc_grants,nfc_id)==Result::Ok);
    assert(configure(Dataset::NfcProfiles,nfc_id)==Result::Ok);
    assert(!nfc_panel_access()); // local Saved Tags grant alone is insufficient
    strcpy(nfc_grants.refs[1],"Panel");assert(set_grants(nfc_id,nfc_grants)==Result::Ok);
    assert(nfc_panel_access());
    nfc_grants.refs[1][0]=0;assert(set_grants(nfc_id,nfc_grants)==Result::Ok);
    assert(!nfc_panel_access());
    auto_lock();
    assert(nfc_profile_save(0,profile)==0);
    assert(preferences.isKey("protected")&&!preferences.isKey("profiles"));
    assert(read_profiles(ToolId::NfcSaved,out)==Result::Ok&&out.find("v1\n")==0);
    assert(read_profiles(ToolId::NfcEmulator,out)==Result::Denied&&out.empty());
    // Explicit SD copy preserves original internal profiles and sealed policy.
    unsigned copied=0;assert(nfc_library::migrate_legacy(copied)&&copied==1);
    assert(nfc_library::migrate_legacy(copied)&&copied==1);
    NfcProfile library;assert(nfc_library::load("Legacy","Private card",library)&&!strcmp(library.payload,"Private NFC text"));
    assert(preferences.isKey("protected")&&SD.exists("/nfc/profiles/Legacy/Private card.nfc"));
    assert(sim_sd_files["/nfc/profiles/Legacy/Private card.nfc"]->compare(0,5,"TWENC")==0);
    assert(!nfc_library::save("Legacy",library));
    assert(!nfc_library::save("../Vault",library));
    assert(nfc_library::export_ndef(library));
    assert(sim_sd_files["/nfc/exports/Private card.ndef"]->compare(0,5,"TWENC")==0);
    assert(nfc_library::import_ndef("Private card",library,true)&&!strcmp(library.payload,"Private NFC text"));
    assert(nfc_library::export_native(library));
    assert(sim_sd_files["/nfc/exports/Private card.nfc"]->compare(0,5,"TWENC")==0);
    assert(nfc_library::import_native("Private card",library,true)&&!strcmp(library.payload,"Private NFC text"));
    auto& backup=*sim_sd_files["/nfc/exports/Private card.nfc"];backup.back()^=1;
    assert(!nfc_library::import_native("Private card",library,true)&&!library.payload[0]);backup.back()^=1;
    nfc_library::Page nfc_page;assert(nfc_library::list("Legacy",0,"Private",nfc_page)&&nfc_page.count==1);
    assert(unlock("a test master passphrase")==Result::Ok);
    strcpy(nfc_grants.refs[1],"tool:nfc/emulator");assert(set_grants(nfc_id,nfc_grants)==Result::Ok);
    auto_lock();assert(nfc_profile_get(0,profile,ToolId::NfcEmulator)&&!strcmp(profile.payload,"Private NFC text"));
    assert(set_locked()==Result::Ok);
    assert(!nfc_profile_get(0,profile,ToolId::NfcEmulator));
    assert(!nfc_library::load("Legacy","Private card",library)&&!library.payload[0]);
    assert(!nfc_library::import_ndef("Private card",library,true)&&!library.payload[0]);
    assert(!nfc_library::import_native("Private card",library,true)&&!library.payload[0]);
    assert(read_profiles(ToolId::NfcSaved,out)==Result::Locked&&out.empty());
    preferences.remove("protected");preferences.putString("profiles","v1\n");preferences.end();
    assert(read_profiles(ToolId::NfcSaved,out)==Result::Authentication&&out.empty());
    // Manual v1 containers or unsupported version never fall through to plaintext.
    auto f=SD.open(path(Dataset::NfcBefore),FILE_WRITE);f.print("TWENC");f.close();
    assert(read(Dataset::NfcBefore,out)==Result::Authentication&&out.empty());
    // Named snapshot storage remains bounded and keeps its dataset policy.
    NfcReadResult capture;capture.status=NfcReadStatus::Ok;capture.technology=NfcTechnology::A;
    capture.uid_length=4;capture.memory_first=4;capture.memory_unit=4;capture.memory_length=16;
    uint8_t snapshot[nfc_snapshot::MaxBytes];size_t bytes=nfc_snapshot::encode(capture,snapshot,sizeof(snapshot));assert(bytes);
    assert(write_nfc_file(Dataset::NfcAfter,"/nfc/snapshots/after/Test.nfs",snapshot,bytes)==Result::Ok);
    assert(write_nfc_file(Dataset::NfcAfter,"/nfc/snapshots/after/Test.nfs",snapshot,bytes)==Result::Exists);
    assert(read_nfc_file(Dataset::NfcAfter,"/nfc/snapshots/after/Test.nfs",out)==Result::Ok);
    NfcReadResult recovered;assert(nfc_snapshot::decode(reinterpret_cast<const uint8_t*>(out.data()),out.size(),recovered)&&nfc_snapshot::comparable(capture,recovered));
    assert(read_nfc_file(Dataset::NfcBefore,"/nfc/snapshots/after/Test.nfs",out)==Result::Denied&&out.empty());
    assert(!nfc_file_path(Dataset::NfcProfiles,"/nfc/profiles/../Vault.nfc"));
    std::string oversized(513,'x');assert(write_nfc_file(Dataset::NfcProfiles,"/nfc/exports/TooLarge.nfc",oversized.data(),oversized.size())==Result::Invalid);
    assert(tool_catalog_index("Encryption")==-1);
}
