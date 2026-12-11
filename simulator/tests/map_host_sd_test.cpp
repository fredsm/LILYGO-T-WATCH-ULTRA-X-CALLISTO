#include "SD.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    namespace fs=std::filesystem;
    auto root=fs::temp_directory_path()/("callisto-map-sd-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup{fs::path p;~Cleanup(){std::error_code ec;fs::remove_all(p,ec);}} cleanup{root};
    CHECK(sim_sd_prepare_root(root));
    for(auto name:{"map","maps/mapsdata","maps/index/routing","maps/inbox","maps/cache","maps/savedplaces","maps/routes"})CHECK(fs::is_directory(root/name));
    auto file=root/"maps/mapsdata/example.pmtiles";
    {std::ofstream f(file,std::ios::binary);f<<"fixture";}
    CHECK(sim_sd_prepare_root(root));
    CHECK(sim_sd_host_mount(root));
    CHECK(SD.exists("/maps/mapsdata/example.pmtiles"));
    auto f=SD.open("/maps/mapsdata/example.pmtiles",FILE_READ);
    CHECK(f&&f.size()==7&&f.seek(2)&&f.read()=='x');f.close();
    CHECK(!SD.open("/maps/mapsdata/example.pmtiles",FILE_WRITE));
    CHECK(!SD.remove("/maps/mapsdata/example.pmtiles"));
    CHECK(!SD.rename("/maps/mapsdata/example.pmtiles","/maps/mapsdata/other.pmtiles"));
    CHECK(fs::file_size(file)==7);
    auto v=SD.open("/maps/routes/new.route",FILE_WRITE);CHECK(v&&v.print("test")==4);v.close();
    CHECK(SD.exists("/maps/routes/new.route")&&!fs::exists(root/"maps/routes/new.route"));
    return 0;
}
