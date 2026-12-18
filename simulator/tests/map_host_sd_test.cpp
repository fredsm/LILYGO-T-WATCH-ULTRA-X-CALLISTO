#include "SD.h"
#include "../../src/map_pmtiles_provider.h"
#include "../../src/map_library_index.h"
#include "../../src/storage_manager.h"
#include <cstdlib>
#include <cstring>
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
    for(auto name:{"map","maps/mapsdata","maps/index/routing","maps/index/search","maps/inbox","maps/cache","maps/savedplaces","maps/savedplaces/import","maps/savedplaces/export","maps/routes"})CHECK(fs::is_directory(root/name));
    auto file=root/"maps/mapsdata/example.pmtiles";
    {std::ofstream f(file,std::ios::binary);f<<"fixture";}
    CHECK(sim_sd_prepare_root(root));
    // Sparse on Linux CI. Windows hosts can opt in if they have 512 MiB free.
#ifdef _WIN32
    const bool large=std::getenv("CALLISTO_LARGE_MAP_TEST")!=nullptr;
#else
    const bool large=true;
#endif
    constexpr uint64_t far_offset=uint64_t(512)*1024*1024;
    if(large){
        std::ofstream region(root/"maps/mapsdata/region.pmtiles",std::ios::binary);
        unsigned char h[127]{};
        std::memcpy(h,"PMTiles",7);h[7]=3;
        auto set=[&](unsigned at,uint64_t v){for(unsigned i=0;i<8;++i)h[at+i]=uint8_t(v>>(8*i));};
        set(8,127);set(16,5);set(56,far_offset);set(64,5);
        h[97]=h[98]=h[99]=1;
        region.write(reinterpret_cast<const char*>(h),127);
        region.write("\x01\x00\x01\x05\x01",5); // z0, one direct tile
        region.seekp(far_offset);region.write("\x1a\x03\x0a\x01x",5);
        CHECK(region.good());
    }
    CHECK(sim_sd_host_mount(root));
    if(large){
        sim::hardware.sd_ready=true;storage_init(true);
        StorageAccess lease;CHECK(bool(lease));
        static maps::LibraryIndex catalog;
        CHECK(maps::refresh_library_index(catalog)&&catalog.count==2);
        CHECK(catalog.entries[1].bytes==far_offset+5&&catalog.entries[1].status==maps::LibraryStatus::Compatible);
        uint8_t* data=nullptr;size_t bytes=0;maps::TileEncoding encoding{};
        CHECK(maps::read_pmtiles_tile({0,0,0},data,bytes,&encoding,"/maps/mapsdata/region.pmtiles")==maps::TileStatus::Ready);
        CHECK(encoding==maps::TileEncoding::MVT&&bytes==5&&data[4]=='x');std::free(data);
    }
    CHECK(SD.exists("/maps/mapsdata/example.pmtiles"));
    auto f=SD.open("/maps/mapsdata/example.pmtiles",FILE_READ);
    CHECK(f&&!f.isDirectory()&&f.size()==7&&f.seek(2)&&f.read()=='x');f.close();
    CHECK(SD.exists("/maps/mapsdata")&&!SD.open("/maps/mapsdata",FILE_READ));
    CHECK(!SD.open("/maps/mapsdata/example.pmtiles",FILE_WRITE));
    CHECK(!SD.remove("/maps/mapsdata/example.pmtiles"));
    CHECK(!SD.rename("/maps/mapsdata/example.pmtiles","/maps/mapsdata/other.pmtiles"));
    CHECK(fs::file_size(file)==7);
    auto v=SD.open("/maps/routes/new.route",FILE_WRITE);CHECK(v&&v.print("test")==4);v.close();
    CHECK(SD.exists("/maps/routes/new.route")&&!fs::exists(root/"maps/routes/new.route"));
    CHECK(fs::exists(root/".sim-state/maps/routes/new.route"));
    CHECK(SD.rename("/maps/routes/new.route","/maps/routes/renamed.route"));
    auto append=SD.open("/maps/routes/renamed.route",FILE_APPEND);CHECK(append&&append.print("!") == 1);append.close();
    // Simulate a fresh process mounting the same folder.
    sim_sd_files.clear();sim_sd_dirs.clear();sim_sd_host_files.clear();sim_sd_generated.clear();sim_sd_root.clear();
    CHECK(sim_sd_host_mount(root));
    auto recovered=SD.open("/maps/routes/renamed.route",FILE_READ);CHECK(recovered&&recovered.size()==5&&recovered.seek(4)&&recovered.read()=='!');recovered.close();
    CHECK(SD.remove("/maps/routes/renamed.route")&&!fs::exists(root/".sim-state/maps/routes/renamed.route"));
    sim_sd_root.clear();
    auto volatile_file=SD.open("/maps/routes/volatile.route",FILE_WRITE);CHECK(volatile_file&&!volatile_file.isDirectory()&&volatile_file.print("ram")==3);volatile_file.close();
    CHECK(!fs::exists(root/".sim-state/maps/routes/volatile.route"));
    return 0;
}
