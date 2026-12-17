#include "../../src/map_search_index.h"
#include "../../src/map_search.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include "gsi2_fixture.hpp"
#include "osm_gsi2_fixture.hpp"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include <vector>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
static uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
static bool install(const char* path,const uint8_t* b,size_t n){auto f=SD.open(path,FILE_WRITE);if(!f)return false;auto wrote=f.write(b,n);f.close();return wrote==n;}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    const char* path="/maps/index/search/NC.gsi2";CHECK(valid_search_index_path(path));CHECK(!valid_search_index_path("/maps/index/search/NC.gsi"));CHECK(!valid_search_index_path("/maps/index/search/../private.gsi2"));
    CHECK(install(path,gsi2_fixture,sizeof(gsi2_fixture)));
    SearchHit hits[4];unsigned count=0;SearchReport report;
    CHECK(search_index_file(path,"TRAIL",nullptr,hits,4,count,report));CHECK(count==4&&report.matched==4&&report.scanned==4&&!std::strcmp(hits[0].location.name,"Trail")&&!std::strcmp(hits[1].location.name,"Trail parking"));
    count=0;report={};CHECK(search_index_file(path,"125 trail st",nullptr,hits,4,count,report));CHECK(count==1&&!std::strcmp(hits[0].location.name,"Office")&&hits[0].kind==SearchKind::Address&&report.scanned==4);
    count=0;report={};CHECK(search_index_file(path,"business office",nullptr,hits,4,count,report));CHECK(count==1&&!std::strcmp(hits[0].location.name,"Office"));
    count=0;report={};CHECK(search_index_file(path,"imaginary",nullptr,hits,4,count,report)&&!count&&!report.scanned&&report.files==1);
    count=0;report={};RoutePoint near{353000000,-800000000,false};CHECK(search_index_file(path,"tra",&near,hits,4,count,report)&&count==4&&!std::strcmp(hits[0].location.name,"Trailhead"));
    count=0;report={};report.examined=search_candidate_limit-1;CHECK(search_index_file(path,"Trail",nullptr,hits,4,count,report)&&report.limited&&report.examined==search_candidate_limit&&count==1);
    count=0;SearchReport cancelled;CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,cancelled,[](void*){return true;}));CHECK(cancelled.cancelled&&!count);
    unsigned calls=0;cancelled={};CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,cancelled,[](void* p){return ++*static_cast<unsigned*>(p)>15;},&calls));CHECK(cancelled.cancelled&&!count);
    std::vector<uint8_t> corrupt(gsi2_fixture,gsi2_fixture+sizeof(gsi2_fixture));
    corrupt[8]^=1;CHECK(install(path,corrupt.data(),corrupt.size()));SearchReport bad;CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,bad)&&!count&&bad.invalid==1);
    corrupt.assign(gsi2_fixture,gsi2_fixture+sizeof(gsi2_fixture));auto blob=u32(corrupt.data()+36);corrupt[blob+12]^=1;CHECK(install(path,corrupt.data(),corrupt.size()));bad={};CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,bad)&&!count&&bad.invalid==1);
    corrupt.assign(gsi2_fixture,gsi2_fixture+sizeof(gsi2_fixture));auto dict=u32(corrupt.data()+24);auto post=u32(corrupt.data()+28);uint32_t trail=0;for(uint32_t i=dict;i<post;i+=search_token_entry_bytes)if(!std::strcmp(reinterpret_cast<const char*>(corrupt.data()+i),"trail")){trail=i;break;}CHECK(trail);auto first=u32(corrupt.data()+trail+32);corrupt[post+first*search_posting_bytes]^=1;CHECK(install(path,corrupt.data(),corrupt.size()));bad={};CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,bad)&&!count&&bad.invalid==1);
    corrupt.assign(gsi2_fixture,gsi2_fixture+sizeof(gsi2_fixture));corrupt[trail+40]^=1;CHECK(install(path,corrupt.data(),corrupt.size()));bad={};CHECK(!search_index_file(path,"Trail",nullptr,hits,4,count,bad)&&!count&&bad.invalid==1);
    // The same firmware reader consumes real PBF-derived desktop GSI2.
    const char* osm_path="/maps/index/search/osm.gsi2";CHECK(install(osm_path,osm_gsi2_fixture,sizeof(osm_gsi2_fixture)));
    report={};count=0;CHECK(search_index_file(osm_path,"125 Main Street 28115",nullptr,hits,4,count,report)&&count==1&&hits[0].kind==SearchKind::Address);
    CHECK(!std::strcmp(hits[0].location.name,"125 Main Street")&&hits[0].location.point.lat_e7==350000010&&hits[0].location.point.lon_e7==-800000010);
    report={};count=0;CHECK(search_index_file(osm_path,"pharmacy",nullptr,hits,4,count,report)&&count==1&&!std::strcmp(hits[0].location.name,"Example Pharmacy"));
    report={};count=0;CHECK(search_index_file(osm_path,"Example Park",nullptr,hits,4,count,report)&&count==1&&hits[0].kind==SearchKind::Poi);
    report={};count=0;CHECK(search_index_file(osm_path,"Long Hike",nullptr,hits,4,count,report)&&count==1&&hits[0].kind==SearchKind::Trail);
    auto* mem=storage_allocate(sizeof(SearchResults));CHECK(mem);auto* result=new(mem) SearchResults{};
    SearchRequest req;std::strcpy(req.query,"Trail");GeographicLocation loc;loc.source=LocationSource::Saved;std::strcpy(loc.name,"Trail");
    CHECK(search_add_location(req,*result,loc));loc.source=LocationSource::Map;CHECK(search_add_location(req,*result,loc));CHECK(result->count==2&&result->hits[0].location.source==LocationSource::Saved);
    req.filter=SearchFilter::Personal;loc.source=LocationSource::Imported;CHECK(!search_add_location(req,*result,loc));
    CHECK(search_coordinate("35.5, -80.8",loc)&&loc.point.lat_e7==355000000&&loc.point.lon_e7==-808000000);CHECK(!search_coordinate("91,0",loc));std::free(mem);
    return 0;
}
