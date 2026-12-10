#include "../../src/map_overlay_loader.h"
#include "../../src/map_overlay_view.h"
#include "../../src/map_guidance.h"
#include "../../src/map_scope.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
static bool write(const char* path,const char* text){auto f=SD.open(path,FILE_WRITE);if(!f)return false;bool ok=f.write(reinterpret_cast<const uint8_t*>(text),std::strlen(text))==std::strlen(text);f.close();return ok;}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);storage_sim_defer(true);
    Scope scope;scope.basemap=BasemapPreference::None;std::strcpy(scope.primary,"/map/Trails");CHECK(save_scope(scope));
    CHECK(write("/map/Trails/A.gpx","<gpx><trk><name>Trail</name><trkseg><trkpt lat='35' lon='-80'/><trkpt lat='35.001' lon='-80'/></trkseg></trk></gpx>"));
    CHECK(write("/map/Trails/B.geojson",R"({"type":"Point","coordinates":[-80,35]})"));
    CHECK(write("/map/Trails/C.kml","<kml><Placemark><Point><coordinates>-80,35</coordinates></Point></Placemark></kml>"));
    CHECK(write("/map/Elsewhere/D.gpx","<gpx><wpt lat='0' lon='0'/></gpx>"));
    static LayerRules rules;auto disabled=layer_rule(rules,"/map/Trails/C.kml");disabled.enabled=false;CHECK(set_layer_rule(rules,disabled)&&save_layer_rules(rules));
    auto gen=storage_stats().media_generation;
    CHECK(overlay_request(gen)&&overlay_pending()&&!overlay_request(gen));
    CHECK(storage_sim_pump()&&overlay_poll());
    const auto* scene=overlay_scene();CHECK(scene&&scene->files==2&&scene->count==2&&scene->line_count==1&&scene->waypoint_count==1);
    unsigned count=0;
    CHECK(overlay_segments(*scene,{35.0005,-80},16,410,502,10,[](const OverlaySegment& s,void* p){if(s.a.x>=0&&s.b.x<410)++*static_cast<unsigned*>(p);},&count)==1&&count==1);
    float d[2];CHECK(route_distances(scene->points,2,d));
    Guidance g;for(unsigned i=0;i<3;++i)update_guidance(g,scene->points,d,2,{35.0005,-80.001},false);
    CHECK(g.off_route&&g.progress.valid&&g.progress.off_route_m>35);
    update_guidance(g,scene->points,d,2,{35.0005,-80},false);CHECK(g.off_route);
    update_guidance(g,scene->points,d,2,{35.0005,-80},false);CHECK(!g.off_route);
    update_guidance(g,scene->points,d,2,{35.001,-80},false);CHECK(g.arrived);
    update_guidance(g,scene->points,d,2,{35,-80},true);CHECK(g.arrived);
    overlay_cancel();CHECK(!overlay_scene());
    CHECK(overlay_request(gen));overlay_cancel();CHECK(storage_sim_pump());CHECK(!overlay_poll()&&!overlay_scene()&&!overlay_pending());
    CHECK(overlay_request(gen));storage_media_removed();CHECK(storage_sim_pump());CHECK(!overlay_poll()&&!overlay_scene());
    storage_sim_defer(false);return 0;
}
