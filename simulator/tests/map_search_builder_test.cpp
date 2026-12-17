#include "../../src/map_search_builder.h"
#include "../../src/map_search_index.h"
#include "../../src/storage_manager.h"
#include "../../src/pmtiles_reader.h"
#include "SD.h"
#include "watch_gsi2_fixture.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    // Querying/pausing the idle builder does not require an allocated workspace.
    CHECK(!search_build_running()&&search_build_progress().phase==SearchBuildPhase::Idle);
    search_build_pause();search_build_tick();CHECK(search_build_progress().phase==SearchBuildPhase::Idle);
    const char* source="/maps/mapsdata/search-test.pmtiles";
    {StorageAccess access;CHECK(bool(access));auto f=SD.open(source,FILE_WRITE);CHECK(f&&f.write(pmtiles_gsi2_fixture,sizeof(pmtiles_gsi2_fixture))==sizeof(pmtiles_gsi2_fixture));f.close();}
    int z,x,y;CHECK(pmtiles::tile_coordinates(19078479,z,x,y)&&z==12&&x==3423&&y==1763);
    CHECK(search_build_start(source));
    // Temporary SD maintenance between committed batches is not a reason
    // to abandon the running build. No file lease is held between steps.
    CHECK(storage_exclusive_acquire());search_build_tick();
    CHECK(search_build_running()&&search_build_progress().phase==SearchBuildPhase::Extract&&search_build_progress().records==0);
    storage_exclusive_release();search_build_tick();search_build_pause();search_build_tick();
    auto progress=search_build_progress();CHECK(progress.phase==SearchBuildPhase::Paused&&progress.records==128&&!search_build_running());
    CHECK(search_build_resume());search_build_tick();notify_map_change(source);search_build_tick();CHECK(!search_build_running()&&search_build_progress().phase==SearchBuildPhase::Paused);
    CHECK(search_build_resume());bool merged=false;for(unsigned i=0;i<400&&search_build_running();++i){search_build_tick();merged|=search_build_progress().phase==SearchBuildPhase::Merge;}
    progress=search_build_progress();CHECK(merged&&progress.phase==SearchBuildPhase::Complete&&progress.records==601&&progress.postings>2048&&!search_build_running());
    char path[64];std::strcpy(path,progress.output);CHECK(valid_search_index_path(path));
    {StorageAccess access;CHECK(bool(access));SearchHit hits[4];unsigned count=0;SearchReport report;CHECK(search_index_file(path,"125 Main Street",nullptr,hits,4,count,report)&&count==1&&!std::strcmp(hits[0].location.name,"125 Main Street"));CHECK(hits[0].location.point.lat_e7==0&&hits[0].location.point.lon_e7==0);
        count=0;report={};CHECK(search_index_file(path,"Location 401 Common",nullptr,hits,4,count,report)&&count==1&&!std::strcmp(hits[0].location.name,"Location 401 Common"));
        auto f=SD.open(source,FILE_READ);CHECK(f&&f.size()==sizeof(pmtiles_gsi2_fixture));f.close();}
    CHECK(search_build_start(source));search_build_tick();CHECK(search_build_progress().phase==SearchBuildPhase::Failed&&!search_build_running());CHECK(SD.exists(path));
    CHECK(!SD.exists("/maps/index/search/.gsib0")&&!SD.exists("/maps/index/search/.gsib1"));
    // An admitted step may drain on pause; discard removes only staged paths.
    const char* other="/maps/mapsdata/search-test-2.pmtiles";
    {StorageAccess access;CHECK(bool(access));auto f=SD.open(other,FILE_WRITE);CHECK(f&&f.write(pmtiles_gsi2_fixture,sizeof(pmtiles_gsi2_fixture))==sizeof(pmtiles_gsi2_fixture));f.close();}
    storage_sim_defer(true);CHECK(search_build_start(other));search_build_pause();CHECK(!search_build_resume()&&!search_build_discard());CHECK(storage_sim_pump());search_build_tick();CHECK(search_build_progress().phase==SearchBuildPhase::Paused);
    CHECK(search_build_discard());CHECK(storage_sim_pump());search_build_tick();storage_sim_defer(false);
    CHECK(search_build_progress().phase==SearchBuildPhase::Idle&&SD.exists(path)&&SD.exists(other)&&!SD.exists("/maps/index/search/.gsib0")&&!SD.exists("/maps/index/search/.gsib1"));
    // A successful discard releases the last snapshot as well as active scratch.
    // Repeated polling must remain idle, and a subsequent explicit request
    // can create fresh state without carrying the previous archive selection.
    search_build_tick();search_build_pause();search_build_tick();
    CHECK(!search_build_running()&&search_build_progress().phase==SearchBuildPhase::Idle);
    CHECK(search_build_start(source));search_build_tick();
    CHECK(!search_build_running()&&search_build_progress().phase==SearchBuildPhase::Failed&&SD.exists(path));
    return 0;
}
