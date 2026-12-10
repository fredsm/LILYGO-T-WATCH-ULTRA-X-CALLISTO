#include "../../src/map_search_index.h"
#include "../../src/map_search.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
static void u32(uint8_t* p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=uint8_t(n>>(8*i));}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    const char* path="/maps/index/search/NC.gsi";CHECK(valid_search_index_path(path));CHECK(!valid_search_index_path("/maps/index/search/../private.gsi"));
    uint8_t records[3][256]{};std::strcpy(reinterpret_cast<char*>(records[0]+12),"Trail parking");std::strcpy(reinterpret_cast<char*>(records[1]+12),"Trail");std::strcpy(reinterpret_cast<char*>(records[2]+12),"Office");std::strcpy(reinterpret_cast<char*>(records[2]+76),"Trail Street");
    uint32_t h=2166136261u;for(auto& rec:records)for(auto b:rec)h=(h^b)*16777619u;
    uint8_t header[32]{};std::memcpy(header,"GSI1",4);u32(header+4,1);u32(header+8,256);u32(header+12,3);u32(header+16,h);
    auto f=SD.open(path,FILE_WRITE);CHECK(f);CHECK(f.write(header,sizeof(header))==sizeof(header));CHECK(f.write(&records[0][0],sizeof(records))==sizeof(records));f.close();
    SearchHit hits[2];unsigned count=0;SearchReport report;
    CHECK(search_index_file(path,"TRAIL",nullptr,hits,2,count,report));CHECK(count==2&&report.matched==3&&!std::strcmp(hits[0].location.name,"Trail")&&!std::strcmp(hits[1].location.name,"Trail parking"));
    count=0;SearchReport cancelled;CHECK(!search_index_file(path,"Trail",nullptr,hits,2,count,cancelled,[](void*){return true;}));CHECK(cancelled.cancelled&&!count);
    records[1][12]='X';f=SD.open(path,FILE_WRITE);CHECK(f.write(header,sizeof(header))==sizeof(header));CHECK(f.write(&records[0][0],sizeof(records))==sizeof(records));f.close();
    count=0;SearchReport bad;CHECK(!search_index_file(path,"Trail",nullptr,hits,2,count,bad)&&!count&&bad.invalid==1);
    auto* mem=storage_allocate(sizeof(SearchResults));CHECK(mem);auto* result=new(mem) SearchResults{};
    SearchRequest req;std::strcpy(req.query,"Trail");GeographicLocation loc;loc.source=LocationSource::Saved;std::strcpy(loc.name,"Trail");
    CHECK(search_add_location(req,*result,loc));loc.source=LocationSource::Map;CHECK(search_add_location(req,*result,loc));CHECK(result->count==2&&result->hits[0].location.source==LocationSource::Saved);
    req.filter=SearchFilter::Personal;loc.source=LocationSource::Imported;CHECK(!search_add_location(req,*result,loc));
    CHECK(search_coordinate("35.5, -80.8",loc)&&loc.point.lat_e7==355000000&&loc.point.lon_e7==-808000000);CHECK(!search_coordinate("91,0",loc));std::free(mem);
    return 0;
}
