#include "../../src/map_active_index.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    static LibraryIndex lib,restored;static SpatialIndex active;static LayerRules rules;
    lib.count=3;
    for(unsigned i=0;i<3;++i){auto& e=lib.entries[i];e.status=LibraryStatus::Compatible;e.pack.tile_type=1;e.pack.max_zoom=18;e.bytes=1024;e.fingerprint=i+1;}
    std::strcpy(lib.entries[0].pack.path,"/maps/mapsdata/NC/a.pmtiles");
    std::strcpy(lib.entries[1].pack.path,"/maps/mapsdata/NC/b.pmtiles");
    std::strcpy(lib.entries[2].pack.path,"/maps/mapsdata/World/c.pmtiles");
    CHECK(write_library_index(lib)&&read_library_index(restored)&&restored.count==3);
    Scope s;clear_collections(s);CHECK(set_collection(s,"/maps/mapsdata/NC",true));
    CHECK(build_active_index(s,&rules,restored,active)&&active.count==2);
    auto rule=layer_rule(rules,lib.entries[0].pack.path);rule.enabled=false;CHECK(set_layer_rule(rules,rule));
    apply_spatial_rules(active,s,&rules);
    CHECK(active.count==2&&!pack_eligible(active,0)&&pack_eligible(active,1));
    unsigned ranked[3];CHECK(rank_candidates(active,s,{6,0,0},ranked,3)==1&&ranked[0]==1);
    rule.enabled=true;rule.min_zoom=8;CHECK(set_layer_rule(rules,rule));apply_spatial_rules(active,s,&rules);
    CHECK(zoom_candidate_count(active,6)==1&&zoom_candidate_count(active,8)==2);
    rule.min_zoom=0;CHECK(set_layer_rule(rules,rule));apply_spatial_rules(active,s,&rules);
    CHECK(zoom_candidate_count(active,6)==2);
    rule.enabled=false;CHECK(set_layer_rule(rules,rule));apply_spatial_rules(active,s,&rules);
    CHECK(set_collection(s,"/maps/mapsdata/World",true));CHECK(build_active_index(s,&rules,restored,active)&&active.count==3&&zoom_candidate_count(active,6)==2);
    clear_collections(s);CHECK(build_active_index(s,&rules,restored,active)&&!active.count);
    CHECK(!SD.exists("/maps/index/active.bin"));
    // Three independently indexed archives, no gap at either zoom transition.
    std::strcpy(restored.entries[1].pack.path,"/maps/mapsdata/USA/b.pmtiles");
    restored.entries[0].pack.min_zoom=9;restored.entries[0].pack.max_zoom=15;
    restored.entries[0].bytes=uint64_t(512)*1024*1024;
    restored.entries[1].pack.min_zoom=6;restored.entries[1].pack.max_zoom=8;
    restored.entries[2].pack.max_zoom=5;
    CHECK(set_collection(s,"/maps/mapsdata",true));
    CHECK(build_active_index(s,nullptr,restored,active)&&active.count==3);
    unsigned order[3]{};
    for(int z=0;z<=15;++z){
        CHECK(rank_candidates(active,s,{z,0,0},order,3)==1);
        CHECK(order[0]==unsigned(z<6?2:z<9?1:0));
    }
    CHECK(!zoom_candidate_count(active,16));
    // Highest location zoom is determined by the published pack bounds,
    // without opening archives or scanning tile directories.
    for(unsigned i=0;i<3;++i){auto& p=active.packs[i];p.bounded=true;p.south=33;p.north=37;p.west=-85;p.east=-75;}
    active.packs[1].west=-125;active.packs[1].east=-65;
    active.packs[2].bounded=false;
    CHECK(location_zoom_mask(active,{35,-80})&(1u<<15));
    CHECK(!(location_zoom_mask(active,{40,-100})&(1u<<15)));
    CHECK(location_zoom_mask(active,{0,0})&(1u<<5));
    active.packs[0].west=170;active.packs[0].east=-170;
    CHECK(location_zoom_mask(active,{35,-179})&(1u<<15));
    CHECK(!(location_zoom_mask(active,{35,0})&(1u<<15)));
    active.legacy_zoom_levels=1u<<12;CHECK(location_zoom_mask(active,{0,0})&(1u<<12));
    auto f=SD.open(library_index_path,FILE_WRITE);CHECK(f);uint8_t broken=0;f.write(&broken,1);f.close();
    CHECK(!read_library_index(restored));
    CHECK(SD.remove(library_index_path));CHECK(!read_library_index(restored));
    auto overlay=SD.open("/maps/mapsdata/NC/trail.gpx",FILE_WRITE);CHECK(overlay);const char* text="<gpx/>";overlay.write(reinterpret_cast<const uint8_t*>(text),std::strlen(text));overlay.close();
    CHECK(refresh_library_index(lib)&&lib.count==1&&lib.entries[0].status==LibraryStatus::Overlay);
    CHECK(read_library_index(restored)&&restored.count==1);
    LibraryRefreshStats stats;
    CHECK(refresh_library_index(lib,false,&stats)&&stats.cache_read&&stats.reused==1&&stats.inspected==0&&!stats.cache_written);
    overlay=SD.open("/maps/mapsdata/NC/trail.gpx",FILE_WRITE);CHECK(overlay);overlay.print("<gpx>changed</gpx>");overlay.close();
    CHECK(refresh_library_index(lib,false,&stats)&&stats.inspected==1&&stats.cache_written);
    CHECK(refresh_library_index(lib,true,&stats)&&stats.inspected==1&&stats.cache_written);
    Scope subset;clear_collections(subset);CHECK(set_collection(subset,"/maps/mapsdata/NC",true));
    auto other=SD.open("/maps/mapsdata/outside.gpx",FILE_WRITE);CHECK(other);other.print("<gpx/>");other.close();
    CHECK(refresh_library_index(lib)&&lib.count==2);
    overlay=SD.open("/maps/mapsdata/NC/trail.gpx",FILE_WRITE);CHECK(overlay);overlay.print("<gpx>updated again</gpx>");overlay.close();
    CHECK(refresh_library_index(lib,false,&stats,&subset)&&lib.count==1&&stats.inspected==1&&stats.cache_written);
    CHECK(read_library_index(restored)&&restored.count==2);
    CHECK(refresh_library_index(lib,false,&stats,&subset)&&stats.reused==1&&!stats.cache_written&&!stats.removed);
    CHECK(SD.remove("/maps/mapsdata/outside.gpx")&&refresh_library_index(lib));
    consume_map_change();notify_map_change("/maps/cache/a");CHECK(!consume_map_change());
    notify_map_change("/MAPS/MapsData/USA/new.pmtiles");CHECK(consume_map_change()&&!consume_map_change());
    CHECK(SD.rename("/maps/mapsdata/NC/trail.gpx","/maps/mapsdata/NC/new.gpx"));
    CHECK(refresh_library_index(lib,false,&stats)&&stats.removed==1&&stats.inspected==1);
    CHECK(SD.remove("/maps/mapsdata/NC/new.gpx"));
    CHECK(refresh_library_index(lib,false,&stats)&&stats.removed==1&&lib.count==0);
    // A directly selected file can disappear; preserve scope, prune its row.
    Scope gone;clear_collections(gone);CHECK(set_collection(gone,"/maps/mapsdata/NC/removed.gpx",true));
    auto disposable=SD.open("/maps/mapsdata/NC/removed.gpx",FILE_WRITE);CHECK(disposable);disposable.print("<gpx/>");disposable.close();
    CHECK(refresh_library_index(lib,false,&stats,&gone)&&lib.count==1);
    CHECK(SD.remove("/maps/mapsdata/NC/removed.gpx"));
    CHECK(refresh_library_index(lib,false,&stats,&gone)&&lib.count==0&&stats.removed==1&&stats.cache_written);
    CHECK(read_library_index(restored)&&restored.count==0);
    CHECK(refresh_library_index(lib,false,&stats,&gone)&&!stats.removed&&!stats.cache_written);
    active.count=3;active.rules_applied=false;
    for(unsigned i=0;i<3;++i){active.packs[i]=SpatialPack{};active.packs[i].tile_type=1;active.packs[i].min_zoom=i*5;active.packs[i].max_zoom=i*5+8;}
    s.basemap=BasemapPreference::Vector;active.buckets_ready=false;
    unsigned slow[3],fast[3];auto n=rank_candidates(active,s,{6,1,1},slow,3);
    prepare_zoom_buckets(active);CHECK(zoom_candidate_count(active,6)==2&&zoom_candidate_count(active,18)==1);
    CHECK(rank_candidates(active,s,{6,1,1},fast,3)==n&&n==2&&fast[0]==slow[0]&&fast[1]==slow[1]);
    CHECK(rank_candidates(active,s,{19,0,0},fast,3)==0&&rank_candidates(active,s,{6,64,0},fast,3)==0);
    LibraryEntry one{},two{};one.kind=two.kind=LayerKind::Archive;one.status=two.status=LibraryStatus::Compatible;one.bytes=two.bytes=128;one.fingerprint=two.fingerprint=7;one.pack.tile_type=two.pack.tile_type=1;
    CHECK(possible_duplicate(one,two));two.fingerprint=8;CHECK(!possible_duplicate(one,two));two.fingerprint=7;two.pack.tile_type=2;CHECK(!possible_duplicate(one,two));
    SpatialPack pack{};pack.tile_type=1;pack.max_zoom=18;LayerRule layer{};layer.role=SourceRole::VectorOverlay;layer.group=2;layer.opacity=60;layer.min_zoom=8;
    CHECK(configure_pack(pack,layer,BasemapPreference::Hybrid)&&pack.role==SourceRole::VectorOverlay&&pack.min_zoom==8&&pack.opacity==60);
    CHECK(!configure_pack(pack,layer,BasemapPreference::RasterOnly));
    active.count=1;active.packs[0]=pack;prepare_zoom_buckets(active);s.basemap=BasemapPreference::Hybrid;
    CHECK(rank_candidates(active,s,{10,1,1},fast,3)==0);
    CHECK(rank_candidates(active,s,{10,1,1},fast,3,SourceRole::VectorOverlay,2)==1);
    return 0;
}
