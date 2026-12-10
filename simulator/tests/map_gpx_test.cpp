#include "../../src/map_gpx.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
struct Input{const char* p;size_t left;};
static size_t read(void* v,uint8_t* b,size_t n){auto& i=*static_cast<Input*>(v);n=std::min(n,std::min(i.left,size_t(7)));std::memcpy(b,i.p,n);i.p+=n;i.left-=n;return n;}
static GpxStatus parse(const char* p,GpxData& d){Input i{p,std::strlen(p)};return parse_gpx(read,&i,d);}
int main(){
    static RoutePoint points[16];static GpxData d;d.points=points;d.capacity=16;
    const char* xml="<?xml version=\"1.0\"?><g:gpx xmlns:g=\"http://www.topografix.com/GPX/1/1\"><g:trk><g:name>Trail &amp; Ridge</g:name><g:trkseg><g:trkpt lat='35' lon='-80'/><g:trkpt lon='-80' lat='35.001'/></g:trkseg><g:trkseg><g:trkpt lat='36' lon='-81'/></g:trkseg></g:trk><g:rte><g:rtept lat='1' lon='2'/><g:rtept lat='2' lon='3'/></g:rte><g:wpt lat='35' lon='-80'><g:name>Camp</g:name></g:wpt></g:gpx>";
    CHECK(parse(xml,d)==GpxStatus::Ready&&d.count==5&&d.line_count==2&&d.waypoint_count==1);
    CHECK(d.lines[0].track&&d.lines[0].count==3&&!std::strcmp(d.lines[0].name,"Trail & Ridge"));
    CHECK(!d.lines[1].track&&d.lines[1].first==3&&d.lines[1].count==2);
    CHECK(points[0].starts_segment&&!points[1].starts_segment&&points[2].starts_segment&&points[3].starts_segment);
    CHECK(!std::strcmp(d.waypoints[0].name,"Camp"));
    float cumulative[3];CHECK(route_distances(points,3,cumulative)&&cumulative[2]==cumulative[1]);
    CHECK(parse("<gpx><trk><trkseg><trkpt lat='91' lon='0'/></trkseg></trk></gpx>",d)==GpxStatus::Invalid&&!d.count);
    CHECK(parse("<gpx><wpt lat='0' lon='0'></gpx>",d)==GpxStatus::Invalid&&!d.waypoint_count);
    CHECK(parse("<!DOCTYPE gpx SYSTEM 'external'><gpx/>",d)==GpxStatus::Invalid);
    CHECK(parse("<gpx/><gpx/>",d)==GpxStatus::Invalid);
    d.capacity=1;CHECK(parse(xml,d)==GpxStatus::Limit&&!d.count);d.capacity=16;
    sim::hardware.sd_ready=true;storage_init(true);
    auto f=SD.open("/map/trail.gpx",FILE_WRITE);CHECK(f);CHECK(f.write(reinterpret_cast<const uint8_t*>(xml),std::strlen(xml))==std::strlen(xml));f.close();
    CHECK(load_gpx("/map/trail.gpx",d)==GpxStatus::Ready&&d.count==5);
    CHECK(load_gpx("/map/../trail.gpx",d)==GpxStatus::Invalid);
    return 0;
}
