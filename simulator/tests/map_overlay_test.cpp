#include "../../src/map_overlay.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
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
    return 0;
}
