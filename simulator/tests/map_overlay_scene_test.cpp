#include "../../src/map_overlay_loader.h"
#include "../../src/map_overlay_view.h"
#include "../../src/map_guidance.h"
#include "../../src/map_scope.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include "Preferences.h"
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
    // Discovery inspects PMTiles v3 magic/version, not merely the suffix.
    // These header probes test overlay menu classification, not tile decoding.
    CHECK(write("/map/Trails/contours.pmtiles","PMTiles\x03"));
    CHECK(write("/map/Trails/base.pmtiles","PMTiles\x03"));
    CHECK(write("/map/Trails/invalid.pmtiles","placeholder"));
    auto contours=layer_rule(rules,"/map/Trails/contours.pmtiles");
    contours.role=SourceRole::VectorOverlay;contours.opacity=60;contours.priority=30;
    auto invalid=layer_rule(rules,"/map/Trails/invalid.pmtiles");invalid.role=SourceRole::VectorOverlay;
    CHECK(set_layer_rule(rules,invalid)&&set_layer_rule(rules,contours)&&save_map_settings(scope,rules));
    auto gen=storage_stats().media_generation;
    CHECK(overlay_request(gen)&&overlay_pending()&&!overlay_request(gen));
    CHECK(storage_sim_pump()&&overlay_poll());
    const auto* scene=overlay_scene();CHECK(scene&&scene->files==2&&scene->count==2&&scene->line_count==1&&scene->waypoint_count==1);
    unsigned count=0;
    CHECK(overlay_segments(*scene,{35.0005,-80},16,410,502,10,[](const OverlaySegment& s,void* p){if(s.a.x>=0&&s.b.x<410)++*static_cast<unsigned*>(p);},&count)==1&&count==1);
    // Recorded GPX is independently switchable from imported trail geometry.
    static OverlayScene recorded_scene;recorded_scene.count=2;recorded_scene.line_count=1;
    recorded_scene.points[0]=scene->points[0];recorded_scene.points[1]=scene->points[1];
    recorded_scene.lines[0]=scene->lines[0];recorded_scene.lines[0].recorded=true;
    CHECK(overlay_segments(recorded_scene,{35.0005,-80},16,410,502,10,[](const OverlaySegment& s,void* p){if(s.recorded)++*static_cast<unsigned*>(p);},&count,-1,false)==0);
    count=0;CHECK(overlay_segments(recorded_scene,{35.0005,-80},16,410,502,10,[](const OverlaySegment& s,void* p){if(s.recorded)++*static_cast<unsigned*>(p);},&count,-1,true)==1&&count==1);
    RoutePoint live[4];CHECK(route_point(35,-80,live[0])&&route_point(35.0002,-80,live[1])&&route_point(35.0006,-80,live[2])&&route_point(35.0008,-80,live[3]));
    live[2].starts_segment=true;
    OverlaySegment latest{};auto take=[](const OverlaySegment& s,void* p){*static_cast<OverlaySegment*>(p)=s;};
    CHECK(live_track_segments(live,4,{35.0004,-80},16,410,502,1,take,&latest)==1);
    auto expected=map_geometry::screen_point(route_coordinate(live[3]),{35.0004,-80},16,410,502);
    CHECK(std::fabs(latest.b.y-expected.y)<1);
    CHECK(live_track_segments(live,4,{35.0004,-80},16,410,502,10,take,&latest)==2);
    CHECK(live_track_segments(nullptr,4,{35,-80},16,410,502,10,take,&latest)==0);
    RoutePoint slow[10];for(unsigned i=0;i<10;++i)CHECK(route_point(35+i*0.00001,-80,slow[i]));
    // Individual steps are subpixel at this zoom but the aggregate is visible.
    CHECK(live_track_segments(slow,10,{35.00004,-80},15,410,502,10,take,&latest)>0);
    // Dots are evenly spaced along the line, not merely at recorded points.
    struct Dots {map_geometry::Point p[128];unsigned n=0;} dots;
    auto sample=[](map_geometry::Point p,void* v){auto& d=*static_cast<Dots*>(v);if(d.n<128)d.p[d.n++]=p;};
    CHECK(live_track_dots(live,4,{35.0004,-80},16,410,502,128,7,sample,&dots)>2);
    const auto gap_a=map_geometry::screen_point(route_coordinate(live[1]),{35.0004,-80},16,410,502);
    const auto gap_b=map_geometry::screen_point(route_coordinate(live[2]),{35.0004,-80},16,410,502);
    for(unsigned i=0;i<dots.n;++i)CHECK(dots.p[i].y<=gap_b.y+0.01||dots.p[i].y>=gap_a.y-0.01);
    dots.n=0;CHECK(live_track_dots(slow,10,{35.00004,-80},18,410,502,128,7,sample,&dots)>1);
    for(unsigned i=1;i<dots.n;++i)CHECK(std::fabs(std::hypot(dots.p[i].x-dots.p[i-1].x,dots.p[i].y-dots.p[i-1].y)-7)<0.01);
    dots.n=0;CHECK(live_track_dots(live,4,{35.0004,-80},16,410,502,2,7,sample,&dots)==2);
    float d[2];CHECK(route_distances(scene->points,2,d));
    Guidance g;for(unsigned i=0;i<3;++i)update_guidance(g,scene->points,d,2,{35.0005,-80.001},false);
    CHECK(g.off_route&&g.progress.valid&&g.progress.off_route_m>35);
    update_guidance(g,scene->points,d,2,{35.0005,-80},false);CHECK(g.off_route);
    update_guidance(g,scene->points,d,2,{35.0005,-80},false);CHECK(!g.off_route);
    update_guidance(g,scene->points,d,2,{35.001,-80},false);CHECK(g.arrived);
    update_guidance(g,scene->points,d,2,{35,-80},true);CHECK(g.arrived);
    CHECK(scene->choice_count==4);
    bool enabled[4]{};bool hidden=false,tiled=false;
    for(unsigned i=0;i<4;++i){
        const auto& item=scene->choices[i];
        CHECK(!std::strstr(item.path,"base.pmtiles")&&!std::strstr(item.path,"invalid.pmtiles"));
        if(std::strstr(item.path,"C.kml"))hidden=!item.enabled;
        if(item.tiled)tiled=item.enabled&&!std::strcmp(item.path,contours.path);
        enabled[i]=!item.tiled;
    }
    CHECK(hidden&&tiled);
    const auto serial=scene->serial;
    CHECK(!save_overlay_visibility(serial+1,enabled,4));
    CHECK(save_overlay_visibility(serial,enabled,4));
    CHECK(load_map_settings(scope,rules)&&scope.basemap==BasemapPreference::None);
    CHECK(layer_rule(rules,disabled.path).enabled);
    auto saved=layer_rule(rules,contours.path);
    CHECK(!saved.enabled&&saved.priority==30&&saved.opacity==60&&saved.role==SourceRole::VectorOverlay);
    overlay_cancel();CHECK(!overlay_scene());
    CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()->files==3&&overlay_scene()->choice_count==4);
    // Temporary history uses only selected native GPX files, including a
    // disabled file explicitly requested by the user, without saving rules.
    const char* track="/maps/mapsdata/Tracks/Selected.gpx";
    CHECK(write(track,"<gpx creator='CALLISTO Track Logger v1'><trk><trkseg><trkpt lat='35' lon='-80'/><trkpt lat='35.001' lon='-80'/></trkseg></trk></gpx>"));
    CHECK(write("/maps/mapsdata/Tracks/Unselected.gpx","<gpx creator='CALLISTO Track Logger v1'><trk><trkseg><trkpt lat='1' lon='2'/><trkpt lat='2' lon='3'/></trkseg></trk></gpx>"));
    CHECK(write("/maps/mapsdata/Tracks/NotRecorded.gpx","<gpx><trk><trkseg><trkpt lat='1' lon='2'/><trkpt lat='2' lon='3'/></trkseg></trk></gpx>"));
    // The combined settings record is authoritative once created. Persist
    // this fixture there, not in the legacy standalone rules key.
    auto track_rule=layer_rule(rules,track);track_rule.enabled=false;CHECK(set_layer_rule(rules,track_rule)&&save_map_settings(scope,rules));
    CHECK(load_layer_rules(rules)&&!layer_rule(rules,track).enabled);
    Scope selection;clear_collections(selection);CHECK(set_collection(selection,track,true)&&set_collection(selection,"/maps/mapsdata/Tracks/NotRecorded.gpx",true));
    overlay_cancel();CHECK(overlay_request(gen,&selection)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()&&overlay_scene()->temporary&&overlay_scene()->files==1&&overlay_scene()->failed==1&&overlay_scene()->count==2);
    bool temporary_visibility[2]{};CHECK(!save_overlay_visibility(overlay_scene()->serial,temporary_visibility,2));
    CHECK(load_scope(scope)&&collection_selected(scope,"/map/Trails"));CHECK(load_layer_rules(rules)&&!layer_rule(rules,track).enabled);
    CHECK(SD.remove(track)&&SD.remove("/maps/mapsdata/Tracks/Unselected.gpx")&&SD.remove("/maps/mapsdata/Tracks/NotRecorded.gpx"));
    // A selected Tracks folder remains valid after its files are deleted.
    Scope empty;clear_collections(empty);CHECK(set_collection(empty,track_data_root,true));
    CHECK(save_map_settings(empty,rules));
    overlay_cancel();CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll());
    CHECK(!overlay_scene()&&!overlay_pending());
    CHECK(save_map_settings(scope,rules));
    CHECK(!save_overlay_visibility(serial,enabled,4));
    CHECK(overlay_request(gen));CHECK(overlay_set_recovery_paused(true)&&overlay_recovery_paused());
    CHECK(storage_sim_pump()&&!overlay_poll()&&!overlay_scene()&&!overlay_pending());
    CHECK(!overlay_request(gen));
    Preferences p;CHECK(p.begin("map-recovery",true));CHECK(p.getBool("overlay-pause",false));p.end();
    Scope retained;CHECK(load_scope(retained)&&collection_selected(retained,"/map/Trails"));
    CHECK(overlay_set_recovery_paused(false)&&!overlay_recovery_paused());
    CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll()&&overlay_scene());
    overlay_cancel();
    CHECK(overlay_request(gen));overlay_cancel();CHECK(storage_sim_pump());CHECK(!overlay_poll()&&!overlay_scene()&&!overlay_pending());
    CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll());
    const auto before_removal=overlay_scene()->serial;
    CHECK(overlay_request(gen));storage_media_removed();
    CHECK(storage_sim_pump()&&!overlay_poll());
    CHECK(!save_overlay_visibility(before_removal,enabled,4));
    overlay_cancel();CHECK(!overlay_scene());
    storage_sim_defer(false);return 0;
}
