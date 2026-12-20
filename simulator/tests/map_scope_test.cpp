#include "../../src/map_scope.h"
#include "../../src/data_format.h"
#include "../../src/map_profile_config.h"
#include "../../src/map_spatial_index.h"
#include "../../src/map_archive.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include "Preferences.h"
#include "../../src/flash_preferences.h"
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using namespace maps;
static unsigned scan_checks=0;
static bool limited_scan(){return ++scan_checks<5;}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    for(const char* p:{"/maps","/maps/mapsdata","/maps/index","/maps/index/routing","/maps/index/search","/maps/cache","/maps/savedplaces","/maps/routes","/maps/inbox","/maps/savedplaces/import","/maps/savedplaces/export"})CHECK(SD.exists(p));
    CHECK(!SD.exists("/map"));CHECK(storage_ensure_map_folders());
    sim_sd_dirs.erase("/maps/mapsdata");CHECK(storage_ensure_map_folders()&&SD.exists("/maps/mapsdata"));
    for(const char* p:{"/map/USA/NC/a.pmtiles","/map/USA/NC/Blue Ridge/b.pmtiles.parts","/map/USA/NC/Blue Ridge/b.pmtiles.000","/map/USA/NC/Blue Ridge/hike.gpx","/map/USA/NC/Blue Ridge/camp.geojson","/map/USA/SC/c.pmtiles","/map/World/world.pmtiles","/map/India/i.pmtiles","/map/12/1/2.png"}){
        auto file=SD.open(p,FILE_WRITE);CHECK(bool(file));
        if(std::strstr(p,".pmtiles.parts"))file.print("PMTSPLIT1\n127\n127\n");
        else if(std::strstr(p,".pmtiles")&&!std::strstr(p,".000"))file.print("PMTiles\x03");
        else if(std::strstr(p,".gpx"))file.print("<gpx/>");
        else if(std::strstr(p,".geojson"))file.print("{\"type\":\"FeatureCollection\",\"features\":[]}");
        file.close();
    }
    Scope s;CHECK(!load_scope(s));CHECK(s.basemap==BasemapPreference::Vector);
    Scope first;clear_collections(first);CHECK(set_collection(first,track_data_root,true));
    CHECK(save_map_collections(first)&&load_scope(first)&&collection_selected(first,track_data_root));
    CHECK(!valid_folder("/map/../secret"));CHECK(!valid_folder("/map2"));CHECK(!valid_folder("/map//USA"));
    CHECK(valid_folder("/map/USA/Blue Ridge"));CHECK(!in_folder("/map/USA2/x","/map/USA"));
    std::strcpy(s.primary,"/map/USA/NC");s.count=2;std::strcpy(s.additional[0],"/map/USA/NC/Blue Ridge");std::strcpy(s.additional[1],"/map/World");
    CHECK(save_scope(s));Scope copy;CHECK(load_scope(copy)&&copy.count==2&&!std::strcmp(copy.primary,s.primary));
    CHECK(set_collection(copy,track_data_root,true)&&save_map_collections(copy));
    CHECK(load_scope(copy)&&collection_selected(copy,track_data_root));
    CHECK(save_scope(s)&&load_scope(copy)&&!collection_selected(copy,track_data_root));
    static ScopedCatalog cat;FolderPage page;
    {StorageAccess access;CHECK(bool(access));CHECK(list_folders("/map",0,page)&&page.count==3);
    CHECK(scan_scope(copy,cat)&&cat.count==5&&!cat.truncated);
    unsigned primary=0,archives=0;for(unsigned i=0;i<cat.count;++i){primary+=cat.layers[i].primary;archives+=cat.layers[i].kind==LayerKind::Archive;}
    CHECK(primary==4&&archives==3);
    std::strcpy(copy.primary,"/map/USA");copy.count=0;CHECK(scan_scope(copy,cat)&&cat.count==5);}
    CHECK(valid_archive_path("/map/USA/NC/a.pmtiles")&&!valid_archive_path("/map/../bad.pmtiles"));
    static SpatialIndex index;index.count=3;
    auto& a=index.packs[0];std::strcpy(a.path,"/map/USA/raster.pmtiles");a.tile_type=2;a.min_zoom=0;a.max_zoom=18;a.primary=true;a.area=100;
    auto& b=index.packs[1];std::strcpy(b.path,"/map/USA/vector.pmtiles");b.tile_type=1;b.min_zoom=0;b.max_zoom=18;b.area=1000;
    auto& c=index.packs[2];std::strcpy(c.path,"/map/USA/local.pmtiles");c.tile_type=1;c.min_zoom=0;c.max_zoom=18;c.area=10;c.primary=true;
    unsigned order[3];CHECK(rank_candidates(index,s,{2,1,1},order,3)==3&&order[0]==2&&order[1]==1);
    s.basemap=BasemapPreference::Raster;CHECK(rank_candidates(index,s,{2,1,1},order,3)==3&&order[0]==0);
    s.basemap=BasemapPreference::VectorOnly;CHECK(rank_candidates(index,s,{2,1,1},order,3)==2);
    c.bounded=true;c.west=170;c.east=-170;c.south=-80;c.north=80;
    CHECK(intersects_tile(c,{2,0,1})&&intersects_tile(c,{2,3,1})&&!intersects_tile(c,{2,1,1}));
    s.basemap=BasemapPreference::None;CHECK(rank_candidates(index,s,{2,1,1},order,3)==0);
    static LayerRules rules,restored;
    auto rule=layer_rule(rules,"/map/USA/NC/a.pmtiles");rule.priority=70;rule.enabled=false;
    CHECK(set_layer_rule(rules,rule));s.basemap=BasemapPreference::Vector;
    CHECK(save_map_settings(s,rules));Scope restored_scope;
    CHECK(load_map_settings(restored_scope,restored)&&restored.count==1&&restored.items[0].priority==70&&!restored.items[0].enabled);
    CHECK(save_map_profile(0,"Home",s,rules));char name[profile_name_capacity]{};
    CHECK(map_profile_name(0,name,sizeof(name))&&!std::strcmp(name,"Home"));
    CHECK(load_map_profile(0,name,restored_scope,restored)&&restored.items[0].priority==70);
    CHECK(delete_map_profile(0)&&!map_profile_name(0,name,sizeof(name)));
    CHECK(valid_folder("/maps/mapsdata/World")&&valid_archive_path("/maps/mapsdata/World/world.pmtiles"));
    CHECK(!valid_folder("/maps/index")&&!valid_folder("/maps/cache")&&!valid_folder("/maps/mapsdata/../index"));
    CHECK(!map_data_path("/maps/inbox/a.gpx")&&map_inbox_path("/maps/inbox/a.gpx"));
    auto file=SD.open("/maps/mapsdata/World/world.pmtiles",FILE_WRITE);CHECK(bool(file));file.close();
    Scope mixed;std::strcpy(mixed.primary,"/maps/mapsdata");mixed.count=1;std::strcpy(mixed.additional[0],"/map/India");
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(mixed,cat)&&cat.count==2);}
    CHECK(save_map_settings(mixed,rules)&&load_map_settings(restored_scope,restored)&&!std::strcmp(restored_scope.primary,mixed.primary));
    Scope peers;clear_collections(peers);CHECK(valid_scope(peers)&&collection_count(peers)==0);
    CHECK(set_collection(peers,"/maps/mapsdata/World",true)&&set_collection(peers,"/map/India",true));
    CHECK(peers.version==2&&collection_count(peers)==2&&collection_selected(peers,"/map/India"));
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(peers,cat)&&cat.count==2);CHECK(!cat.layers[0].primary&&!cat.layers[1].primary);}
    CHECK(set_collection(peers,"/maps/mapsdata/World",false)&&collection_count(peers)==1&&collection_selected(peers,"/map/India"));
    CHECK(set_collection(peers,"/map/India",false)&&collection_count(peers)==0&&valid_scope(peers));
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(peers,cat)&&cat.count==0);}
    CHECK(save_map_settings(peers,rules)&&load_map_settings(restored_scope,restored)&&collection_count(restored_scope)==0&&restored_scope.version==2);
    CHECK(!set_collection(peers,"/maps/inbox",true));
    CHECK(set_collection(peers,"/maps/mapsdata/World/world.pmtiles",true));
    {StorageAccess access;CHECK(bool(access));CHECK(list_folders("/maps/mapsdata/World",0,page)&&page.count==1&&page.files[0]);CHECK(scan_scope(peers,cat,false)&&cat.count==1);}
    CHECK(collection_covers(peers,"/maps/mapsdata/World/world.pmtiles")&&!collection_covers(peers,"/maps/mapsdata/World"));
    clear_collections(peers);
    CHECK(set_collection(mixed,"/maps/mapsdata/World",true)&&mixed.version==2&&collection_count(mixed)==3);
    auto layer=layer_rule(rules,"/maps/mapsdata/World/world.pmtiles");layer.role=SourceRole::VectorOverlay;layer.opacity=60;layer.group=2;layer.order=3;layer.min_zoom=6;layer.max_zoom=16;
    CHECK(set_layer_rule(rules,layer));mixed.basemap=BasemapPreference::Hybrid;
    CHECK(save_map_settings(mixed,rules)&&load_map_settings(restored_scope,restored));
    auto saved=layer_rule(restored,layer.path);CHECK(saved.role==layer.role&&saved.opacity==60&&saved.group==2&&saved.order==3&&saved.min_zoom==6&&saved.max_zoom==16&&restored_scope.basemap==BasemapPreference::Hybrid);
    CHECK(save_map_profile(1,"Hybrid",mixed,rules)&&load_map_profile(1,name,restored_scope,restored));
    CHECK(layer_rule(restored,layer.path).opacity==60);
    CHECK(SD.exists(track_data_root));
    auto trk=SD.open("/maps/mapsdata/Tracks/test.gpx",FILE_WRITE);CHECK(bool(trk));trk.print("<gpx/>");trk.close();
    auto hidden=SD.open("/maps/mapsdata/Tracks/.recording",FILE_WRITE);CHECK(bool(hidden));hidden.close();
    Scope tracks;clear_collections(tracks);
    CHECK(set_collection(tracks,map_data_root,true));
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(tracks,cat));for(unsigned i=0;i<cat.count;++i)CHECK(!in_folder(cat.layers[i].path,track_data_root));}
    CHECK(set_collection(tracks,"/maps/mapsdata/Tracks/test.gpx",true));
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(tracks,cat));bool found=false;for(unsigned i=0;i<cat.count;++i)found|=!std::strcmp(cat.layers[i].path,"/maps/mapsdata/Tracks/test.gpx");CHECK(found);
    CHECK(list_folders(track_data_root,0,page)&&page.count==1&&page.files[0]);}
    CHECK(set_collection(tracks,track_data_root,true));
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(tracks,cat));unsigned found=0;for(unsigned i=0;i<cat.count;++i)found+=in_folder(cat.layers[i].path,track_data_root);CHECK(found==1);}
    // Waypoint groups are selectable but never decoded as ordinary map tiles/GPX.
    CHECK(SD.exists("/maps/mapsdata/Waypoints"));
    {auto f=SD.open("/maps/mapsdata/Waypoints/Hike.csv",FILE_WRITE);CHECK(bool(f));f.print("#CALLISTO,WAYPOINTS,1,0,2,1\n001,35,-80\n");f.close();}
    CHECK(set_collection(tracks,"/maps/mapsdata/Waypoints/Hike.csv",true));
    {StorageAccess access;CHECK(bool(access));CHECK(list_folders("/maps/mapsdata/Waypoints",0,page));bool found=false;for(unsigned i=0;i<page.count;++i)found|=page.files[i]&&!std::strcmp(page.names[i],"Hike.csv");CHECK(found);CHECK(scan_scope(tracks,cat));for(unsigned i=0;i<cat.count;++i)CHECK(!in_folder(cat.layers[i].path,"/maps/mapsdata/Waypoints"));
    CHECK(scan_managed_collections(tracks,cat));found=false;for(unsigned i=0;i<cat.count;++i)found|=cat.layers[i].kind==LayerKind::WaypointGroup&&!std::strcmp(cat.layers[i].path,"/maps/mapsdata/Waypoints/Hike.csv");CHECK(found);}
    {StorageAccess access;CHECK(bool(access));
        auto f=SD.open("/maps/mapsdata/World/mislabeled.gpx",FILE_WRITE);CHECK(f);f.print("{\"type\":\"Point\",\"coordinates\":[-80,35]}");f.close();
        f=SD.open("/maps/mapsdata/World/unknown.txt",FILE_WRITE);CHECK(f);f.print("not map data");f.close();
        CHECK(scan_managed_collections(tracks,cat));bool geo=false,unknown=false;
        for(unsigned i=0;i<cat.count;++i){const auto& row=cat.layers[i];if(!strcmp(row.path,"/maps/mapsdata/World/mislabeled.gpx"))geo=row.kind==LayerKind::GeoJSON&&row.issue==FileIssue::None;if(!strcmp(row.path,"/maps/mapsdata/World/unknown.txt"))unknown=row.issue==FileIssue::UnknownFormat;}
        CHECK(geo&&unknown);CHECK(SD.remove("/maps/mapsdata/World/mislabeled.gpx")&&SD.remove("/maps/mapsdata/World/unknown.txt"));
    }
    // Recovery is flash-only, keeps other collections, rules, provider settings
    // and named profiles intact, and never removes GPX or waypoint files.
    MapProfileConfig config;config.zoom=1;tracks.basemap=BasemapPreference::Hybrid;
    CHECK(apply_full_map_profile(tracks,rules,config));
    storage_media_removed();sim::hardware.sd_ready=false;
    CHECK(recover_map_collections(false)&&load_map_settings(restored_scope,restored));
    CHECK(collection_count(restored_scope)==2&&collection_selected(restored_scope,map_data_root)&&collection_selected(restored_scope,"/maps/mapsdata/Waypoints/Hike.csv"));
    CHECK(restored_scope.basemap==BasemapPreference::Hybrid&&layer_rule(restored,layer.path).opacity==60);
    MapProfileConfig active;CHECK(load_active_profile_config(active)&&active.zoom==1);
    // Download settings use a PSRAM-backed profile buffer and save without
    // losing collection overrides or other active profile fields.
    auto scratch=map_config_scratch<MapProfileConfig>();CHECK(scratch&&load_active_profile_config(*scratch));
    std::strcpy(scratch->download.url,"https://example.test/region.pmtiles");
    std::strcpy(scratch->download.destination,"/maps/mapsdata/World/region.pmtiles");
    CHECK(save_active_profile_config(*scratch)&&load_active_profile_config(active));
    CHECK(active.zoom==1&&!std::strcmp(active.download.url,scratch->download.url));
    CHECK(load_scope(restored_scope)&&collection_count(restored_scope)==2);
    scratch.reset();
    CHECK(recover_map_collections(false,true)&&load_scope(restored_scope)&&collection_count(restored_scope)==1&&collection_selected(restored_scope,map_data_root));
    CHECK(recover_map_collections(true)&&load_scope(restored_scope)&&!collection_count(restored_scope));
    CHECK(load_active_profile_config(active)&&active.zoom==1&&map_profile_name(1,name,sizeof(name)));
    // A small collection commit succeeds even when NVS refuses a full profile
    // rewrite, preserving the file rules, named profile and provider settings.
    Scope selection;clear_collections(selection);CHECK(set_collection(selection,track_data_root,true));
    CHECK(set_collection(selection,"/maps/mapsdata/Waypoints",true));
    sim_flash_preferences_fail_key="settings";
    CHECK(!save_map_settings(selection,rules)&&save_map_collections(selection));
    CHECK(load_map_settings(restored_scope,restored)&&collection_selected(restored_scope,track_data_root)&&collection_selected(restored_scope,"/maps/mapsdata/Waypoints"));
    CHECK(layer_rule(restored,layer.path).opacity==60&&load_active_profile_config(active)&&active.zoom==1);
    {FlashPreferences p;CHECK(p.begin("map-catalog",true));CHECK(p.getBytesLength("collections")<128);p.end();}
    sim_flash_preferences_fail_key="collections";
    CHECK(set_collection(selection,track_data_root,false)&&!save_map_collections(selection));
    CHECK(load_scope(restored_scope)&&collection_selected(restored_scope,track_data_root));
    sim_flash_preferences_fail_key=nullptr;
    // Applying the exact original full profile supersedes the collection
    // override even if removing the stale key fails.
    sim_flash_preferences_fail_remove_key="collections";
    CHECK(apply_full_map_profile(tracks,rules,config)&&load_scope(restored_scope));
    CHECK(collection_count(restored_scope)==collection_count(tracks)&&collection_selected(restored_scope,map_data_root));
    sim_flash_preferences_fail_remove_key=nullptr;
    sim::hardware.sd_ready=true;CHECK(SD.exists("/maps/mapsdata/Tracks/test.gpx")&&SD.exists("/maps/mapsdata/Waypoints/Hike.csv"));
    Scope only;clear_collections(only);CHECK(set_collection(only,track_data_root,true));
    CHECK(remove_collections_under(only,track_data_root)&&valid_scope(only)&&!collection_count(only));
    CHECK(set_collection(only,track_data_root,true)&&set_collection(only,"/maps/mapsdata/TracksBackup",true)&&set_collection(only,"/maps/mapsdata/Tracks/test.gpx",true));
    CHECK(remove_collections_under(only,track_data_root)&&valid_scope(only)&&collection_count(only)==1&&collection_selected(only,"/maps/mapsdata/TracksBackup"));
    // Exercise multiple PSRAM worklist chunks and the depth limit without
    // making the scanner open a directory per nesting level.
    storage_media_inserted();
    Scope deep;clear_collections(deep);CHECK(set_collection(deep,"/map/ScanTest",true));
    for(unsigned i=0;i<40;++i){char path[96];std::snprintf(path,sizeof(path),"/map/ScanTest/F%02u/track.gpx",i);auto f=SD.open(path,FILE_WRITE);CHECK(bool(f));f.close();}
    {auto f=SD.open("/map/ScanTest/a/b/c/d/e/f/g/h/inside.gpx",FILE_WRITE);CHECK(bool(f));f.close();}
    {auto f=SD.open("/map/ScanTest/a/b/c/d/e/f/g/h/i/outside.gpx",FILE_WRITE);CHECK(bool(f));f.close();}
    {StorageAccess access;CHECK(bool(access));CHECK(scan_scope(deep,cat,false)&&cat.count==41&&cat.truncated);
        CHECK(list_folders("/map/ScanTest",0,page)&&page.count==24&&page.more);
        CHECK(list_folders("/map/ScanTest",1,page)&&page.count==17&&!page.more);
        scan_checks=0;CHECK(!scan_scope(deep,cat,false,limited_scan));
        CHECK(scan_scope(deep,cat,false)&&cat.count==41);}
    CHECK(storage_stats().local_users==0);
    return 0;
}
