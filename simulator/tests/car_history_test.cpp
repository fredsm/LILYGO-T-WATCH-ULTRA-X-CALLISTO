#include "../../src/car_history.h"
#include "../../src/gps_dbd.h"
#include "../../src/car_finder.h"
#include "../../src/map_scope.h"
#include "../../src/secure_storage.h"
#include "../../src/storage_manager.h"
#include "../../src/vault_manager.h"
#include <SD.h>
#include <lvgl.h>
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using namespace car_history;
int main(){
    lv_init();sim::hardware.sd_ready=true;storage_init(true);CHECK(encryption::init());vault::init();
    CHECK(SD.exists(maps::car_history_root));
    // Empty history root: no decode, no error, no virtual record.
    maps::FolderPage files;CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==0);
    maps::Scope selected;maps::clear_collections(selected);CHECK(maps::set_collection(selected,maps::car_history_root,true));
    CHECK(maps::save_map_collections(selected));CHECK(request_view(&selected,0,visible_limit));CHECK(view()&&view()->count==0);cancel_view();
    // Shared active location migrates without creating history, then works without SD.
    {auto f=SD.open("/car.txt",FILE_WRITE);CHECK(f);f.print("35.1,-80.2\n");f.close();}
    double lat=0,lon=0;CHECK(car_finder_get(&lat,&lon)&&lat==35.1&&lon==-80.2);
    storage_media_removed();sim::hardware.sd_ready=false;
    CHECK(car_finder_save(35.2,-80.3)&&!car_finder_history_queued()&&car_finder_get(&lat,&lon)&&lat==35.2);
    CHECK(car_finder_clear()&&!car_finder_has());
    sim::hardware.sd_ready=true;storage_media_inserted();CHECK(!car_finder_has());
    CHECK(car_finder_save(35.1,-80.2,Source::Gps,4.5f)&&car_finder_history_queued()&&mutation_status()==Status::Ready);
    CHECK(car_finder_save(35.2,-80.3,Source::MapCenter)&&mutation_status()==Status::Ready);
    CHECK(record(35.3,-80.4,Source::MapPick,-1,"Test parking")&&mutation_status()==Status::Ready);
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==1&&files.files[0]);
    char path[96];snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,files.names[0]);CHECK(valid_path(path)&&!valid_path("/maps/mapsdata/car_location_history/../file.csv"));
    CHECK(request_view(nullptr,0,2)&&view()&&view()->count==2&&view()->more&&view()->entries[0].source==Source::MapPick);
    Entry first=view()->entries[0];CHECK(!strcmp(first.name,"Test parking"));cancel_view();
    CHECK(request_view(nullptr,2,2)&&view()&&view()->count==1&&view()->entries[0].accuracy==4.5f);cancel_view();
    // Map sampling uses the bounded algorithm but preserves actual metadata
    // across the whole selection. Standalone pagination is unchanged.
    CHECK(request_view(&selected,0,2,true)&&view()&&view()->count==2&&view()->more);
    CHECK(view()->entries[0].source==Source::MapPick&&view()->entries[1].source==Source::Gps);
    CHECK(view()->entries[0].map_point.kind()==maps::sampling::Kind::CarHistory&&view()->entries[0].map_point.utc==maps::sampling::utc_or_zero(view()->entries[0].time));cancel_view();
    CHECK(car_finder_restore(first.lat,first.lon));CHECK(request_view(&selected,0,visible_limit)&&view()->count==3);cancel_view();
    CHECK(erase(first)&&mutation_status()==Status::Ready&&request_view(&selected,0,visible_limit)&&view()->count==2);cancel_view();
    CHECK(car_finder_clear()&&!car_finder_has());CHECK(request_view(&selected,0,visible_limit)&&view()->count==2);cancel_view();
    // Root and file selection are independent from all map tile scanning.
    static maps::ScopedCatalog catalog;CHECK(maps::scan_scope(selected,catalog)&&catalog.count==0);
    maps::Scope one;maps::clear_collections(one);CHECK(maps::set_collection(one,path,true));CHECK(maps::save_map_collections(one));
    CHECK(request_view(&one,0,visible_limit)&&view()->count==2);cancel_view();
    CHECK(maps::scan_managed_collections(one,catalog)&&catalog.count==1&&catalog.layers[0].kind==maps::LayerKind::CarHistory);
    static maps::LayerRules rules;auto rule=maps::layer_rule(rules,path);rule.enabled=false;
    CHECK(maps::set_layer_rule(rules,rule)&&maps::save_map_settings(one,rules));
    CHECK(request_view(&one,0,visible_limit)&&view()->count==0);cancel_view();
    // Temporary explicit file selection bypasses only persistent display
    // rules, never encryption/grants or the canonical file validator.
    CHECK(!request_view(&selected,0,visible_limit,true,true));
    CHECK(!request_view(&one,0,visible_limit,false,true));
    CHECK(request_view(&one,0,visible_limit,true,true)&&view()->count==2&&view()->files_loaded==1);cancel_view();
    CHECK(!maps::layer_rule(rules,path).enabled);
    maps::Scope missing;maps::clear_collections(missing);CHECK(maps::set_collection(missing,"/maps/mapsdata/car_location_history/2001-01-0000.csv",true));
    CHECK(request_view(&missing,0,visible_limit,true,true)&&view()->count==0&&view()->partial&&view()->files_loaded==0);cancel_view();
    CHECK(request_view(nullptr,0,visible_limit)&&view()->count==2);cancel_view();
    rule.enabled=true;CHECK(maps::set_layer_rule(rules,rule)&&maps::save_map_settings(one,rules));
    // A damaged file remains selectable; it is ignored with a partial report.
    const char* damaged="/maps/mapsdata/car_location_history/2000-01-0000.csv";
    {auto f=SD.open(damaged,FILE_WRITE);CHECK(f);f.print("invalid data\n");f.close();}
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==2);
    CHECK(request_view(&selected,0,visible_limit)&&view()->count==2&&view()->partial);cancel_view();
    CHECK(maps::scan_scope(selected,catalog)&&catalog.count==0);
    CHECK(maps::scan_managed_collections(selected,catalog)&&catalog.count==2);
    bool skipped=false;for(unsigned i=0;i<catalog.count;++i)if(!strcmp(catalog.layers[i].path,damaged))skipped=catalog.layers[i].issue==maps::FileIssue::InvalidData;
    CHECK(skipped);CHECK(SD.remove(damaged));
    {auto f=SD.open(damaged,FILE_WRITE);CHECK(f);f.print("#CALLISTO,WAYPOINTS,1,0,1,1\n");f.close();}
    CHECK(request_view(&selected,0,visible_limit)&&view()->count==2&&view()->partial);cancel_view();CHECK(SD.remove(damaged));
    // Cancelled generation must not publish sensitive data or leave a lease.
    storage_sim_defer(true);CHECK(request_view(&selected,0,visible_limit));cancel_view();CHECK(storage_sim_pump()&&!view());
    CHECK(request_view(&selected,0,visible_limit));storage_media_removed();CHECK(storage_sim_pump()&&!view());cancel_view();storage_media_inserted();storage_sim_defer(false);
    CHECK(clear_all()&&mutation_status()==Status::Ready);CHECK(request_view(&selected,0,visible_limit)&&view()->count==0);cancel_view();
    // Month rollover and recovery of a committed backup, not a partial write.
    for(unsigned i=0;i<34;++i)CHECK(record(35.0+i*0.001,-80.0,Source::Gps)&&mutation_status()==Status::Ready);
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==2);
    snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,files.names[0]);char old[120];snprintf(old,sizeof(old),"%s.secure-old",path);CHECK(SD.rename(path,old));
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==2);
    CHECK(request_view(&selected,0,visible_limit)&&view()->count==34&&SD.exists(path)&&!SD.exists(old));cancel_view();
    CHECK(clear_all()&&mutation_status()==Status::Ready);
    // GPS backup is independently enabled by default, without any Vault.
    static gps_dbd::Blob backup,readback;
    backup.h.identity.verified=3;backup.h.identity.uid[0]=1;backup.h.identity.firmware=42;
    backup.h.coverage.sv[0]=1;backup.h.utc=1800000000;backup.h.uncertainty=5;
    uint8_t entry[20]={0xb5,0x62,0x13,0x80,12,0};
    uint8_t a=0,b=0;for(unsigned i=2;i<18;++i){a+=entry[i];b+=a;}entry[18]=a;entry[19]=b;
    backup.h.bytes=sizeof(entry);backup.h.count=1;memcpy(backup.data,entry,sizeof(entry));
    CHECK(gps_dbd::enabled()&&gps_dbd::sim_store(backup));
    CHECK(sim_sd_files.at("/GPS/receiver-a.dbd")->compare(0,4,"GDP1")==0);
    const std::string previous_plain=*sim_sd_files.at("/GPS/receiver-a.dbd");
    backup.h.utc+=60;CHECK(gps_dbd::sim_store(backup));
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)&&readback.h.utc==backup.h.utc);
    // Corrupt header metadata, not merely a UBX frame; full snapshot checksum rejects it.
    (*sim_sd_files.at("/GPS/receiver-b.dbd"))[12]^=1;
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)&&readback.h.utc==backup.h.utc-60);
    CHECK(gps_dbd::set_enabled(false)&&!gps_dbd::sim_store(backup)&&!gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback));
    CHECK(SD.exists("/GPS/receiver-a.dbd")&&gps_dbd::set_enabled(true));
    // The separate Car Finder Vault policy encrypts new files and denies locked reads.
    CHECK(vault::create("history test master phrase")==vault::Result::Ok);
    vault::Record key{};key.kind=vault::Kind::Key;strcpy(key.title,"Car history key");vault::Grants grants{};strcpy(grants.refs[0],"tool:gps/car");strcpy(grants.refs[1],"GPS");char id[vault::id_size]{};
    CHECK(vault::add(key,grants,id)==vault::Result::Ok);
    char dbd_key[33]{};CHECK(!secure_storage::gps_database_key(dbd_key));
    secure_storage::ProtectionInfo protection;
    CHECK(secure_storage::protection_info(secure_storage::Dataset::GpsDatabase,protection)&&!protection.key[0]&&protection.available&&!strcmp(protection.status,"Not verified"));
    constexpr const char* permits[]={"tool:gps/waypoints","tool:nfc/reader","tool:nfc/reader","tool:nfc/saved","tool:gps/car","GPS"};
    static_assert(sizeof(permits)/sizeof(*permits)==unsigned(secure_storage::Dataset::Count),"Protection grant inventory");
    for(unsigned i=0;i<unsigned(secure_storage::Dataset::Count);++i){
        const auto* tool=secure_storage::protection_tool(secure_storage::Dataset(i));
        CHECK(tool&&!strcmp(tool->reference,permits[i]));
    }
    const auto revision=secure_storage::gps_database_revision();
    CHECK(secure_storage::configure(secure_storage::Dataset::GpsDatabase,id)==vault::Result::Ok);
    CHECK(secure_storage::gps_database_revision()!=revision&&secure_storage::gps_database_key(dbd_key)&&!strcmp(dbd_key,id));
    CHECK(secure_storage::protection_info(secure_storage::Dataset::GpsDatabase,protection)&&!strcmp(protection.key,id)&&!strcmp(protection.status,"Not verified"));
    std::string private_data;CHECK(secure_storage::read(secure_storage::Dataset::GpsDatabase,private_data)==vault::Result::Invalid);
    CHECK(secure_storage::write(secure_storage::Dataset::GpsDatabase,"abc",3)==vault::Result::Invalid);
    CHECK(vault::remove(id)==vault::Result::Denied);
    // Two slots are encrypted with the selected key, recover from damaged
    // newest slot without reading or sending partial plaintext.
    CHECK(!gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)); // no plaintext downgrade
    CHECK(gps_dbd::sim_store(backup));
    CHECK(sim_sd_files.at("/GPS/receiver-a.dbd")->compare(0,5,"TWENC")==0);
    backup.h.utc+=60;CHECK(gps_dbd::sim_store(backup));
    CHECK(sim_sd_files.at("/GPS/receiver-b.dbd")->compare(0,5,"TWENC")==0);
    // Inspection distinguishes observed coexistence from the active policy,
    // without treating either header as authenticated source data.
    {auto part=SD.open("/GPS/receiver.part",FILE_WRITE);CHECK(part&&part.write(reinterpret_cast<const uint8_t*>(previous_plain.data()),previous_plain.size())==previous_plain.size());part.close();
     CHECK(secure_storage::protection_info(secure_storage::Dataset::GpsDatabase,protection));secure_storage::inspect_protection_data(secure_storage::Dataset::GpsDatabase,protection);
     CHECK(!strcmp(protection.data_status,"Mixed formats (unverified)"));CHECK(SD.remove("/GPS/receiver.part"));}
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)&&readback.h.utc==backup.h.utc);
    auto wrong=backup.h.identity;wrong.uid[0]++;CHECK(!gps_dbd::sim_load(wrong,backup.h.utc,readback));
    sim_sd_files.at("/GPS/receiver-b.dbd")->back()^=1;
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)&&readback.h.utc==backup.h.utc-60);
    CHECK(!gps_dbd::sim_load(backup.h.identity,backup.h.utc+gps_dbd::max_age,readback));
    vault::auto_lock();CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback));
    CHECK(vault::set_locked()==vault::Result::Ok);CHECK(!gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback));
    CHECK(!gps_dbd::sim_store(backup)&&sim_sd_files.at("/GPS/receiver-a.dbd")->compare(0,5,"TWENC")==0);
    CHECK(vault::unlock("history test master phrase")==vault::Result::Ok);
    sim::hardware.sd_ready=false;storage_media_removed();
    CHECK(secure_storage::configure(secure_storage::Dataset::GpsDatabase,"")==vault::Result::Ok);
    CHECK(!secure_storage::gps_database_key(dbd_key));
    CHECK(secure_storage::key_in_use(id)&&vault::remove(id)==vault::Result::Denied); // old backup may still exist on removable media
    sim::hardware.sd_ready=true;storage_media_inserted();
    CHECK(secure_storage::protection_info(secure_storage::Dataset::GpsDatabase,protection)&&!protection.key[0]);
    CHECK(gps_dbd::enabled()&&vault::set_locked()==vault::Result::Ok);
    CHECK(!gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)); // old encrypted snapshot not downgraded
    CHECK(gps_dbd::sim_store(backup)&&gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback));
    CHECK(sim_sd_files.at("/GPS/receiver-a.dbd")->compare(0,4,"GDP1")==0);
    // Simulate power loss after staging a verified snapshot but before rename.
    CHECK(SD.rename("/GPS/receiver-a.dbd","/GPS/receiver.part"));
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback));
    backup.h.utc+=60;CHECK(gps_dbd::sim_store(backup)&&!SD.exists("/GPS/receiver.part"));
    CHECK(gps_dbd::sim_load(backup.h.identity,backup.h.utc,readback)&&readback.h.utc==backup.h.utc);
    CHECK(vault::unlock("history test master phrase")==vault::Result::Ok);
    CHECK(secure_storage::configure(secure_storage::Dataset::CarHistory,id)==vault::Result::Ok);vault::auto_lock();
    CHECK(record(35.4,-80.5,Source::Gps)&&mutation_status()==Status::Ready);
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==1);snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,files.names[0]);
    CHECK(sim_sd_files.at(path)->compare(0,5,"TWENC")==0);
    CHECK(request_view(&selected,0,visible_limit)&&view()->count==1);cancel_view();
    CHECK(vault::set_locked()==vault::Result::Ok);CHECK(request_view(&selected,0,visible_limit)&&view()->count==0&&view()->partial);cancel_view();
    maps::Scope protected_file;maps::clear_collections(protected_file);CHECK(maps::set_collection(protected_file,path,true));
    CHECK(request_view(&protected_file,0,visible_limit,true,true)&&view()->count==0&&view()->partial);cancel_view();
    CHECK(clear_all()&&mutation_status()==Status::Failed&&SD.exists(path));CHECK(storage_stats().local_users==0);
    return 0;
}
