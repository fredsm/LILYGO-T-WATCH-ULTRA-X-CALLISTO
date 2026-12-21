#include "../../src/map_overlay.h"
#include "../../src/data_format.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    static RoutePoint points[64];static GpxData d;d.points=points;d.capacity=64;
    const char* geo=R"({"features":[{"geometry":{"coordinates":[[-80,35],[-80,35.001]],"type":"LineString"},"properties":{"name":"Trail"},"type":"Feature"},{"type":"Feature","geometry":{"type":"MultiPoint","coordinates":[[1,2],[3,4]]}},{"type":"Feature","geometry":{"type":"Polygon","coordinates":[[[0,0],[1,0],[1,1],[0,0]]]}}],"type":"FeatureCollection"})";
    CHECK(parse_geojson(geo,std::strlen(geo),d)==GpxStatus::Ready&&d.line_count==2&&d.waypoint_count==2&&d.count==6);
    CHECK(!d.lines[0].boundary&&d.lines[1].boundary&&!std::strcmp(d.lines[0].name,"Trail"));
    CHECK(points[0].starts_segment&&points[2].starts_segment&&points[0].lat_e7==350000000);
    const char* multi=R"({"type":"GeometryCollection","geometries":[{"type":"MultiLineString","coordinates":[[[0,0],[1,1]],[[2,2],[3,3]]]},{"type":"MultiPolygon","coordinates":[[[[0,0],[1,0],[1,1],[0,0]]]]}]})";
    CHECK(parse_geojson(multi,std::strlen(multi),d)==GpxStatus::Ready&&d.line_count==3&&d.lines[2].boundary);
    const char* invalid=R"({"type":"LineString","coordinates":[[0,91],[1,2]]})";
    CHECK(parse_geojson(invalid,std::strlen(invalid),d)==GpxStatus::Invalid&&!d.count);
    CHECK(parse_geojson(geo,std::strlen(geo)-1,d)==GpxStatus::Invalid);
    d.capacity=1;CHECK(parse_geojson(geo,std::strlen(geo),d)==GpxStatus::Limit&&!d.count);d.capacity=64;
    const char* kml=R"(<?xml version="1.0"?><kml xmlns="http://www.opengis.net/kml/2.2"><Document><Placemark><MultiGeometry><Point><coordinates>-80,35,20</coordinates></Point><LineString><coordinates>-80,35 -80,35.001</coordinates></LineString><Polygon><outerBoundaryIs><LinearRing><coordinates>0,0 1,0 1,1 0,0</coordinates></LinearRing></outerBoundaryIs></Polygon></MultiGeometry><name>Park</name></Placemark></Document></kml>)";
    CHECK(parse_kml(kml,std::strlen(kml),d)==GpxStatus::Ready&&d.line_count==2&&d.waypoint_count==1&&d.count==6);
    CHECK(d.lines[1].boundary&&!std::strcmp(d.lines[0].name,"Park")&&!std::strcmp(d.waypoints[0].name,"Park"));
    CHECK(parse_kml(kml,std::strlen(kml)-1,d)==GpxStatus::Invalid&&!d.count);
    const char* dtd="<!DOCTYPE kml SYSTEM 'external'><kml/>";
    CHECK(parse_kml(dtd,std::strlen(dtd),d)==GpxStatus::Invalid);
    sim::hardware.sd_ready=true;storage_init(true);
    auto f=SD.open("/map/test.geojson",FILE_WRITE);CHECK(f);CHECK(f.write(reinterpret_cast<const uint8_t*>(geo),std::strlen(geo))==std::strlen(geo));f.close();
    CHECK(load_overlay("/map/test.geojson",d)==GpxStatus::Ready&&d.line_count==2);
    CHECK(load_overlay("/map/inbox/test.geojson",d)==GpxStatus::Invalid);
    auto renamed=SD.open("/map/renamed.gpx",FILE_WRITE);CHECK(renamed);renamed.print(geo);renamed.close();
    CHECK(load_overlay("/map/renamed.gpx",d)==GpxStatus::Ready&&d.line_count==2);
    auto wrong=SD.open("/map/unknown.gpx",FILE_WRITE);CHECK(wrong);wrong.print("not XML");wrong.close();
    CHECK(load_overlay("/map/unknown.gpx",d)==GpxStatus::Invalid&&!d.count);
    auto recorded=SD.open("/map/recorded.txt",FILE_WRITE);CHECK(recorded);
    recorded.print("<gpx creator=\"CALLISTO Track Logger v1\"><trk><trkseg><trkpt lat=\"1\" lon=\"2\"/><trkpt lat=\"2\" lon=\"3\"/></trkseg></trk></gpx>");recorded.close();
    CHECK(load_overlay("/map/recorded.txt",d)==GpxStatus::Ready&&d.line_count==1&&d.lines[0].recorded);
    std::string late="{\"properties\":{\"padding\":\""+std::string(5000,'x')+"\"},\"coordinates\":[-80,35],\"type\":\"Point\"}";
    auto large=SD.open("/map/late-type.txt",FILE_WRITE);CHECK(large);CHECK(large.print(late.c_str())==late.size());large.close();
    CHECK(load_overlay("/map/late-type.txt",d)==GpxStatus::Ready&&d.waypoint_count==1);
    using data_format::identify;using data_format::Type;
    const char* spoof="{\"properties\":{\"type\":\"Point\"}}";
    CHECK(identify(spoof,std::strlen(spoof))==Type::Unknown);
    const char* waypoint="#CALLISTO,WAYPOINTS,1,0,1,1\n";
    const char* history="#CALLISTO,CAR_HISTORY,1,1\n";
    const char* dated="#CALLISTO,WAYPOINTS,2,0,1,1\n";
    const char* future="#CALLISTO,WAYPOINTS,3,0,1,1\n";
    CHECK(identify(waypoint,std::strlen(waypoint))==Type::Waypoints&&identify(history,std::strlen(history))==Type::CarHistory);
    CHECK(identify(dated,std::strlen(dated))==Type::Waypoints);
    CHECK(identify(future,std::strlen(future))==Type::Unknown);
    uint32_t field=0;const char* digits="4294967295,";
    CHECK(data_format::uint_field(digits,field,',')&&field==UINT32_MAX&&!*digits);
    digits="4294967296,";CHECK(!data_format::uint_field(digits,field,','));
    digits="-1,";CHECK(!data_format::uint_field(digits,field,','));
    return 0;
}
