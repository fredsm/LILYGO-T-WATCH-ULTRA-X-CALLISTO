#include "../../src/car_history.h"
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
    // The separate Car Finder Vault policy encrypts new files and denies locked reads.
    CHECK(vault::create("history test master phrase")==vault::Result::Ok);
    vault::Record key{};key.kind=vault::Kind::Key;strcpy(key.title,"Car history key");vault::Grants grants{};strcpy(grants.refs[0],"tool:gps/car");char id[vault::id_size]{};
    CHECK(vault::add(key,grants,id)==vault::Result::Ok);
    CHECK(secure_storage::configure(secure_storage::Dataset::CarHistory,id)==vault::Result::Ok);vault::auto_lock();
    CHECK(record(35.4,-80.5,Source::Gps)&&mutation_status()==Status::Ready);
    CHECK(maps::list_folders(maps::car_history_root,0,files)&&files.count==1);snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,files.names[0]);
    CHECK(sim_sd_files.at(path)->compare(0,5,"TWENC")==0);
    CHECK(request_view(&selected,0,visible_limit)&&view()->count==1);cancel_view();
    CHECK(vault::set_locked()==vault::Result::Ok);CHECK(request_view(&selected,0,visible_limit)&&view()->count==0&&view()->partial);cancel_view();
    CHECK(clear_all()&&mutation_status()==Status::Failed&&SD.exists(path));CHECK(storage_stats().local_users==0);
    return 0;
}
