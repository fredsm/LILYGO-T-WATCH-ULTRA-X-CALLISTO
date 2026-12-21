#include "../../src/map_overlay_loader.h"
#include "../../src/data_format.h"
#include "../../src/map_overlay_view.h"
#include "../../src/map_guidance.h"
#include "../../src/track_file.h"
#include "../../src/track_export.h"
#include "../../src/map_scope.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include "Preferences.h"
#include <cstdio>
#include <cstring>
#include <string>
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
    // Archives belong to the tile loader, not the geometry scene.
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
    // Manage Files uses the shared collection rules, not a second scene draft.
    CHECK(load_layer_rules(rules)&&!layer_rule(rules,disabled.path).enabled);
    disabled.enabled=true;contours.enabled=false;
    CHECK(set_layer_rule(rules,disabled)&&set_layer_rule(rules,contours)&&save_map_settings(scope,rules));
    CHECK(load_map_settings(scope,rules)&&scope.basemap==BasemapPreference::None);
    CHECK(layer_rule(rules,disabled.path).enabled);
    auto saved=layer_rule(rules,contours.path);
    CHECK(!saved.enabled&&saved.priority==30&&saved.opacity==60&&saved.role==SourceRole::VectorOverlay);
    overlay_cancel();CHECK(!overlay_scene());
    CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()->files==3);
    // Temporary history uses only selected native GPX files, including a
    // disabled file explicitly requested by the user, without saving rules.
    const char* track="/maps/mapsdata/Tracks/Selected.gpx";
    CHECK(write(track,"<gpx creator='CALLISTO Track Logger v1'><trk><trkseg><trkpt lat='35' lon='-80'><time>2023-11-14T22:13:20Z</time></trkpt><trkpt lat='35.001' lon='-80'><time>2023-11-14T17:13:25.123-05:00</time></trkpt></trkseg></trk></gpx>"));
    CHECK(write("/maps/mapsdata/Tracks/Unselected.gpx","<gpx creator='CALLISTO Track Logger v1'><trk><trkseg><trkpt lat='1' lon='2'/><trkpt lat='2' lon='3'/></trkseg></trk></gpx>"));
    CHECK(write("/maps/mapsdata/Tracks/NotRecorded.gpx","<gpx><trk><trkseg><trkpt lat='1' lon='2'/><trkpt lat='2' lon='3'/></trkseg></trk></gpx>"));
    // The combined settings record is authoritative once created. Persist
    // this fixture there, not in the legacy standalone rules key.
    auto track_rule=layer_rule(rules,track);track_rule.enabled=false;CHECK(set_layer_rule(rules,track_rule)&&save_map_settings(scope,rules));
    CHECK(load_layer_rules(rules)&&!layer_rule(rules,track).enabled);
    Scope selection;clear_collections(selection);CHECK(set_collection(selection,track,true)&&set_collection(selection,"/maps/mapsdata/Tracks/NotRecorded.gpx",true));
    overlay_cancel();CHECK(overlay_request(gen,&selection)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()&&overlay_scene()->temporary&&overlay_scene()->files==1&&overlay_scene()->failed==1&&overlay_scene()->count==2);
    CHECK(overlay_scene()->tracks[0].count==2&&overlay_scene()->tracks[0].points[0].utc==1700000000u&&overlay_scene()->tracks[0].points[1].utc==1700000005u);
    CHECK(load_scope(scope)&&collection_selected(scope,"/map/Trails"));CHECK(load_layer_rules(rules)&&!layer_rule(rules,track).enabled);
    {
    // Read both native versions; a v2 pause entry is not a coordinate,
    // and a plain segment break (e.g. GPS loss) is not a manual pause.
    const char* native_events="/maps/mapsdata/Tracks/Events.trk";
    auto nf=SD.open(native_events,FILE_WRITE);CHECK(track_format::write_header(nf,{1700000000,0,5,track_format::pause_version}));
    track_format::Record ev[]={track_format::make(350000000,-800000000,1700000000,0,false,true,false),track_format::make_pause(1700000010,1700000050),track_format::make(350000360,-800000000,1700000060,0,false,true,false),track_format::make(350000360,-800000000,1700000200,0,false,true,false)};
    track_format::Block eb;CHECK(!track_format::prepare(eb,0,ev,4));
    CHECK(track_format::prepare(eb,0,ev,4,track_format::pause_version)&&eb.min_lat()==350000000&&eb.max_lat()==350000360);
    CHECK(track_format::write_block(nf,eb));nf.close();
    CHECK(data_format::identify("CTRK2\r\n",8)==data_format::Type::NativeTrack);
    Scope event_selection;clear_collections(event_selection);CHECK(set_collection(event_selection,native_events,true));
    overlay_cancel();CHECK(overlay_request(gen,&event_selection)&&storage_sim_pump()&&overlay_poll());
    scene=overlay_scene();CHECK(scene&&scene->files==1&&scene->count==3&&scene->tracks[0].count==3);
    const auto& timing=scene->tracks[0].timing;CHECK(timing.first==1700000000&&timing.last==1700000200&&timing.count==1&&!timing.limited);
    CHECK(timing.pauses[0].begin==1700000010&&timing.pauses[0].end==1700000050);
    CHECK(scene->tracks[0].points[1].split()&&scene->tracks[0].points[2].split());
    CHECK(track_export::gpx(native_events)==track_export::Result::Saved);
    auto exported=SD.open("/GPS/TrackExports/Events.gpx",FILE_READ);CHECK(exported);std::string xml;while(exported.available())xml+=char(exported.read());exported.close();
    unsigned locations=0;for(size_t at=0;(at=xml.find("<trkpt ",at))!=std::string::npos;++at)++locations;
    CHECK(locations==3&&SD.remove("/GPS/TrackExports/Events.gpx"));
    overlay_cancel();CHECK(SD.remove(native_events));
    }
    {
    // Bounded metadata storage degrades timing explicitly, not ordinary
    // geometry. A file with many manual pauses still loads its real points.
    const char* many="/maps/mapsdata/Tracks/ManyPauses.trk";
    auto f=SD.open(many,FILE_WRITE);CHECK(track_format::write_header(f,{1700010000,0,5,track_format::pause_version}));
    track_format::Record entries[64];entries[0]=track_format::make(350000000,-800000000,1700010000,0,false,true,false);
    for(unsigned i=1;i<64;++i)entries[i]=track_format::make_pause(1700010000+i*10,1700010000+i*10+5);
    track_format::Block b;CHECK(track_format::prepare(b,0,entries,64,track_format::pause_version)&&track_format::write_block(f,b));
    entries[0]=track_format::make_pause(1700010640,1700010645);entries[1]=track_format::make_pause(1700010650,1700010655);
    entries[2]=track_format::make(350000100,-800000000,1700010700,0,false,true,false);
    CHECK(track_format::prepare(b,64,entries,3,track_format::pause_version)&&track_format::write_block(f,b));f.close();
    b.records[0].bytes[4]^=1;CHECK(!track_format::validate(b,64,track_format::pause_version));
    Scope selected;clear_collections(selected);CHECK(set_collection(selected,many,true));
    overlay_cancel();CHECK(overlay_request(gen,&selected)&&storage_sim_pump()&&overlay_poll());
    scene=overlay_scene();CHECK(scene&&scene->count==2&&scene->tracks[0].count==2);
    CHECK(scene->tracks[0].timing.count==TrackTiming::pause_limit&&scene->tracks[0].timing.limited);
    overlay_cancel();CHECK(SD.remove(many));
    }
    // A collection containing only disabled geometry must not reserve a scene.
    Scope hidden_track;clear_collections(hidden_track);CHECK(set_collection(hidden_track,track,true));
    CHECK(save_map_settings(hidden_track,rules));overlay_cancel();
    CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll()&&!overlay_scene());
    CHECK(SD.remove(track)&&SD.remove("/maps/mapsdata/Tracks/Unselected.gpx")&&SD.remove("/maps/mapsdata/Tracks/NotRecorded.gpx"));
    // A saved native track exceeds the old GPX limit. Display sampling is
    // bounded independently of the existing route overview and full export.
    const char* native="/maps/mapsdata/Tracks/Long.trk";
    auto f=SD.open(native,FILE_WRITE);CHECK(track_format::write_header(f,{1700000000,0,5}));
    track_format::Block block;
    for(unsigned first=0;first<9000;first+=track_format::block_limit){
        track_format::Record pts[track_format::block_limit];unsigned n=std::min(track_format::block_limit,9000-first);
        for(unsigned i=0;i<n;++i){unsigned idx=first+i;pts[i]=track_format::make(350000000+int(idx)*1000,-800000000,1700000000+idx*5,-234,true,idx==0||idx==4500,idx==0);}
        CHECK(track_format::prepare(block,first,pts,n)&&track_format::write_block(f,block));
    }
    const auto original_size=f.size();f.close();
    Scope native_selection;clear_collections(native_selection);CHECK(set_collection(native_selection,native,true));
    overlay_cancel();CHECK(overlay_request(gen,&native_selection)&&storage_sim_pump()&&overlay_poll());
    scene=overlay_scene();CHECK(scene&&scene->files==1&&scene->line_count==1&&scene->lines[0].recorded&&scene->lines[0].simplified);
    const auto& sampled=scene->tracks[0];CHECK(sampled.original_count==9000&&sampled.count<=sampling::map_budget&&sampled.capacity<=sampling::map_budget&&sampled.bounds&&scene->track_bounds.count==sampled.count&&scene->sampled&&!scene->truncated);
    CHECK(sampled.points[0].utc==1700000000u&&sampled.points[sampled.count-1].utc==1700000000u+8999*5);
    bool gap=false;for(unsigned i=1;i<sampled.count;++i)if(sampled.points[i-1].utc<1700000000u+4500*5&&sampled.points[i].utc>=1700000000u+4500*5){CHECK(sampled.points[i].split());gap=true;}CHECK(gap);
    // Dense, straight sections are reduced to a bounded display workload;
    // later points remain visible at high zoom, even beyond point 8192.
    unsigned segments=0;auto increment=[](const OverlaySegment&,void* p){++*static_cast<unsigned*>(p);};
    CHECK(overlay_segments(*scene,{35.45,-80},8,410,502,768,increment,&segments)>0&&segments<768);
    segments=0;CHECK(overlay_segments(*scene,{35.899,-80},17,410,502,768,increment,&segments)>0&&segments<768);
    const auto route_count=scene->count;const auto revision=overlay_scene_revision();overlay_drop_track_samples();
    CHECK(overlay_scene()==scene&&scene->count==route_count&&!scene->tracks[0].points&&overlay_scene_revision()!=revision&&!overlay_pending());
    // Selected but hidden saved tracks retain route metadata only.
    CHECK(save_map_settings(native_selection,rules));overlay_cancel();CHECK(overlay_request(gen,nullptr,false)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()&&overlay_scene()->line_count==1&&!overlay_scene()->tracks[0].points&&overlay_scene()->lines[0].simplified);
    // Multiple file quotas never exceed the common track budget. A small
    // recording gets its own timestamps and endpoints, not starved.
    const char* short_path="/maps/mapsdata/Tracks/Short.trk";f=SD.open(short_path,FILE_WRITE);CHECK(track_format::write_header(f,{1700000000,1,5}));
    track_format::Record pair[]={track_format::make(350000000,-800000000,1700000000,0,false,true,false),track_format::make(350010000,-800000000,1700000005,0,false,false,false)};
    CHECK(track_format::prepare(block,0,pair,2)&&track_format::write_block(f,block));f.close();
    CHECK(set_collection(native_selection,short_path,true));overlay_cancel();CHECK(overlay_request(gen,&native_selection)&&storage_sim_pump()&&overlay_poll());
    scene=overlay_scene();CHECK(scene&&scene->files==2&&scene->line_count==2&&scene->tracks[0].capacity+scene->tracks[1].capacity<=sampling::map_budget);
    CHECK(scene->tracks[1].count==2&&scene->tracks[1].points[0].utc==1700000000u&&scene->tracks[1].points[1].utc==1700000005u&&!scene->lines[1].simplified);
    CHECK(set_collection(native_selection,short_path,false)&&SD.remove(short_path));
    CHECK(track_export::gpx(native,[](void*){return false;})==track_export::Result::Cancelled);
    CHECK(!SD.exists("/GPS/TrackExports/.export.part"));
    CHECK(track_export::gpx(native)==track_export::Result::Saved);
    CHECK(track_export::gpx(native)==track_export::Result::Exists);
    auto exported=SD.open("/GPS/TrackExports/Long.gpx",FILE_READ);CHECK(exported&&exported.size()>original_size);
    std::string xml(exported.size(),'\0');CHECK(exported.read(reinterpret_cast<uint8_t*>(&xml[0]),xml.size())==xml.size());exported.close();
    CHECK(xml.find("<ele>-2.34</ele>")!=std::string::npos&&xml.find("<src>External GPS</src>")!=std::string::npos&&xml.find("<time>2023-11-14T22:13:20Z</time>")!=std::string::npos);
    unsigned exported_points=0;for(size_t i=0;(i=xml.find("<trkpt ",i))!=std::string::npos;++i)++exported_points;CHECK(exported_points==9000);
    f=SD.open(native,FILE_READ);CHECK(f&&f.size()==original_size);f.close();CHECK(!SD.exists("/GPS/TrackExports/.export.part"));
    // Reject a complete, corrupted native block rather than plotting it.
    const char* bad="/maps/mapsdata/Tracks/Bad.trk";f=SD.open(bad,FILE_WRITE);CHECK(track_format::write_header(f,{0,0,5}));
    auto pt=track_format::make(350000000,-800000000,0,0,false,true,false);
    CHECK(track_format::prepare(block,0,&pt,1));block.records[0].bytes[0]^=1;CHECK(track_format::write_block(f,block));f.close();
    CHECK(track_export::gpx(bad)==track_export::Result::Invalid&&!SD.exists("/GPS/TrackExports/Bad.gpx")&&!SD.exists("/GPS/TrackExports/.export.part"));
    CHECK(set_collection(native_selection,bad,true));overlay_cancel();CHECK(overlay_request(gen,&native_selection)&&storage_sim_pump()&&overlay_poll());
    CHECK(overlay_scene()&&overlay_scene()->files==1&&overlay_scene()->failed==1);
    overlay_cancel();CHECK(SD.remove(native)&&SD.remove(bad));
    // A selected Tracks folder remains valid after its files are deleted.
    Scope empty;clear_collections(empty);CHECK(set_collection(empty,track_data_root,true));
    CHECK(save_map_settings(empty,rules));
    overlay_cancel();CHECK(overlay_request(gen)&&storage_sim_pump()&&overlay_poll());
    CHECK(!overlay_scene()&&!overlay_pending());
    CHECK(save_map_settings(scope,rules));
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
    CHECK(overlay_request(gen));storage_media_removed();
    CHECK(storage_sim_pump()&&!overlay_poll());
    overlay_cancel();CHECK(!overlay_scene());
    storage_sim_defer(false);return 0;
}
