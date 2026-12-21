#include "../../src/waypoint_groups.h"
#include "../../src/data_format.h"
#include "../../src/storage_manager.h"
#include "../../src/secure_storage.h"
#include "../../src/track_format.h"
#include <SD.h>
#include <lvgl.h>
#include <cstdio>
#include <ctime>
#include <string>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using vault::Result;
static bool fixture(const char* name,const std::string& data){char path[128];if(!waypoints::path(name,path,sizeof(path)))return false;
    SD.remove(path);auto f=SD.open(path,FILE_WRITE);if(!f)return false;const bool ok=f.write(reinterpret_cast<const uint8_t*>(data.data()),data.size())==data.size();f.close();return ok;}
int main(){
    lv_init();sim::hardware.sd_ready=true;storage_init(true);CHECK(encryption::init());vault::init();
    auto* g=waypoints::allocate();CHECK(g);
    const std::string legacy="#CALLISTO,WAYPOINTS,1,0,2,1\n001,35,-80\n";
    CHECK(fixture("Legacy",legacy));
    CHECK(waypoints::read("Legacy",*g)==Result::Ok&&g->count==1&&g->points[0].utc==0&&g->next_number==2);
    char path[128];CHECK(waypoints::path("Legacy",path,sizeof(path)));CHECK(*sim_sd_files[path]==legacy);
    const auto before=std::time(nullptr);CHECK(waypoints::add("Legacy","002",35.1,-80.1,false)==Result::Ok);const auto after=std::time(nullptr);
    CHECK(waypoints::read("Legacy",*g)==Result::Ok&&g->count==2&&g->points[0].utc==0&&g->next_number==3);
    const auto saved=g->points[1].utc;if(before>=track_format::min_utc&&after<track_format::max_utc)CHECK(saved>=before&&saved<=after);else CHECK(!saved);
    CHECK(sim_sd_files[path]->find(data_format::waypoint_header_v2)==0);
    CHECK(waypoints::remove("Legacy",0)==Result::Ok&&waypoints::read("Legacy",*g)==Result::Ok&&g->points[0].utc==saved);
    const std::string header="#CALLISTO,WAYPOINTS,2,0,1,1\n";
    for(const char* row:{"P,35,-80\n","P,35,-80,-1\n","P,35,-80,4294967296\n","P,35,-80,42\n","P,35,-80,4102444800\n","P,35,-80,1800000000,0\n"}){
        CHECK(fixture("Invalid",header+row));CHECK(waypoints::read("Invalid",*g)==Result::Invalid&&g->count==0);
    }
    CHECK(fixture("Dated",header+"P,35,-80,1800000000\nQ,36,-81,0\n"));
    CHECK(waypoints::read("Dated",*g)==Result::Ok&&g->count==2&&g->points[0].utc==1800000000u&&!g->points[1].utc);
    // A full group using maximum name/coordinate widths does not require a
    // larger secure-storage allocation/size policy, and survives rewriting.
    std::string full=header;char row[100];for(unsigned i=0;i<gps_waypoint_limit;++i){std::snprintf(row,sizeof(row),"%024u,-90.0000000,-180.0000000,1800000000\n",i);full+=row;}
    CHECK(full.size()<8192&&fixture("Full",full)&&waypoints::read("Full",*g)==Result::Ok&&g->count==gps_waypoint_limit);
    CHECK(waypoints::remove("Full",0)==Result::Ok&&waypoints::add("Full","abcdefghijklmnopqrstuvwx",-90,-180,false)==Result::Ok);
    CHECK(waypoints::read("Full",*g)==Result::Ok&&g->count==gps_waypoint_limit&&g->points[0].utc==1800000000u);
    waypoints::release(g);return 0;
}
