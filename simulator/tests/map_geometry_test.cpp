#include "../../src/map_geometry.h"
#include "../../src/gps_display_motion.h"
#include "../../src/map_provider.h"
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace map_geometry;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
    FitBounds history;history.add(project({35,-80},0));history.add(project({35.01,-80.01},0));
    const unsigned levels=(1u<<5)|(1u<<10)|(1u<<15);const int fit=history.zoom(5,15,levels,310,372);
    CHECK(fit==10||fit==15);auto middle=history.center();CHECK(std::abs(middle.lat-35.005)<0.001&&std::abs(middle.lon+80.005)<0.001);
    FitBounds date_line;date_line.add(project({0,179.9},0));date_line.add(project({0,-179.9},0));CHECK(std::abs(date_line.center().lon)>179.9&&date_line.zoom(0,18,0,310,372)>9);
    FitBounds single;single.add(project({0,0},0));CHECK(single.zoom(5,15,levels,310,372)==15);
    Pinch pinch;
    CHECK(pinch.sample({50,100},{150,100})==0);
    CHECK(pinch.sample({154,100},{47,100})==0);
    CHECK(pinch.sample({30,100},{170,100})==1);
    CHECK(pinch.sample({32,100},{169,100})==0);
    CHECK(pinch.sample({50,100},{150,100})==-1);
    pinch={};
    CHECK(pinch.sample({50,100},{220,100})==0);
    const Point anchor{290,320};
    const Coordinate near_date_line{32,179};
    const auto fixed=at_screen(anchor,near_date_line,4,410,502);
    const auto centered=zoom_center(near_date_line,anchor,4,5,410,502);
    const auto after=screen_point(fixed,centered,5,410,502);
    CHECK(std::abs(after.x-anchor.x)<1e-6&&std::abs(after.y-anchor.y)<1e-6);
    const Point moved{310,295};
    const auto moved_center=move_anchor(near_date_line,anchor,moved,4,5,410,502);
    const auto moved_after=screen_point(fixed,moved_center,5,410,502);
    CHECK(std::abs(moved_after.x-moved.x)<1e-6&&std::abs(moved_after.y-moved.y)<1e-6);
    Pinch moving;
    CHECK(moving.sample({80,100},{180,100})==0&&moving.midpoint.x==130);
    CHECK(moving.sample({81,100},{181,100})==0&&moving.midpoint.x==130);
    CHECK(moving.sample({85,104},{185,104})==0&&moving.midpoint.x==135&&moving.midpoint.y==104);
    CHECK(moving.sample({125,104},{135,104})==0&&!moving.baseline);
    CHECK(moving.sample({80,100},{180,100})==0&&moving.baseline==100);
    CHECK(same_view_pixel({100.1,200.2},{100.9,200.8}));
    CHECK(!same_view_pixel({100.9,200.2},{101.0,200.2}));
    CHECK(!same_view_pixel({100.1,200.9},{100.1,201.0}));
    CHECK(!same_view_pixel({0,200},{255,200}));
    const Coordinate home{35.0,-80.0};
    for(int z=0;z<=18;++z){
        auto p=project(home,z);auto c=unproject(p,z);
        CHECK(std::abs(c.lat-home.lat)<1e-8&&std::abs(c.lon-home.lon)<1e-8);
        auto east=at_screen({260,251},home,z,410,502);
        auto pt=screen_point(east,home,z,410,502);
        CHECK(std::abs(pt.x-260)<1e-6&&std::abs(pt.y-251)<1e-6);
    }
    auto p=screen_point({0,-179.9},{0,179.9},10,410,502);
    CHECK(p.x>205&&p.x<400);
    CHECK(std::abs(unproject(project({90,180},18),18).lat-max_lat)<1e-6);
    Point a{-100,100},b{1000,100};CHECK(clip(a,b,410,502));CHECK(a.x>=0&&b.x<=409);
    CHECK(std::abs(a.x)<1e-9&&std::abs(b.x-409)<1e-9);
    CHECK(std::abs(a.y-100)<1e-9&&std::abs(b.y-100)<1e-9);
    a={-1e7,-1e7};b={1e7,1e7};CHECK(clip(a,b,410,502));
    CHECK(a.x>=0&&a.y>=0&&b.x<=409&&b.y<=501);
    CHECK(std::abs(a.x)<1e-6&&std::abs(a.y)<1e-6&&std::abs(b.x-409)<1e-6);
    a={-10,-10};b={-1,-1};CHECK(!clip(a,b,410,502));
    a=screen_point({0,179.9},{0,0},10,410,502);b=screen_point({0,-179.9},{0,0},10,410,502);
    CHECK(!clip_wrapped(a,b,10,410,502));
    CHECK(!std::strcmp(cardinal(0),"N")&&!std::strcmp(cardinal(135),"SE")&&!std::strcmp(cardinal(359),"N"));
    // GNM: presentation-only movement, independent of the real receiver fix.
    gps_display::MotionFilter motion;
    GpsSnapshot f;
    f.valid=true;f.satellites=6;f.lat=35;f.lon=-80;f.fix_ms=1000;
    f.speed_valid=true;f.accuracy_valid=true;f.accuracy_m=5;
    motion.sample(f,true,1000);
    CHECK(motion.frame(1000).valid&&!motion.animating(1200));
    f.lat+=0.00002;f.fix_ms=2000; // stationary wander ~2 m
    motion.sample(f,true,2000);
    CHECK(std::abs(motion.frame(2900).point.lat-35)<1e-8);
    CHECK(!motion.frame(2900).heading_valid&&!motion.animating(2900));
    f.speed_kmph=5;f.course_valid=true;f.course_deg=359;f.fix_ms=3000;
    motion.sample(f,true,3000);
    CHECK(motion.motion()==gps_display::Motion::Walking&&motion.animating(3100));
    CHECK(motion.frame(3300).point.lat>35);
    f.lat+=0.00002;f.course_deg=1;f.fix_ms=4000;
    motion.sample(f,true,4000);
    const auto midpoint=motion.frame(4325);
    CHECK(midpoint.heading_valid&&(midpoint.heading<2||midpoint.heading>358));
    CHECK(std::abs(motion.frame(4800).point.lat-motion.frame(6000).point.lat)<1e-10);
    // Duplicate timestamps must not restart the interpolation clock.
    motion.sample(f,true,4200);
    CHECK(std::abs(motion.frame(4325).point.lat-midpoint.point.lat)<1e-10);
    f.speed_kmph=100;f.course_deg=90;f.lon+=0.0002;f.fix_ms=5000;
    const auto before_drive=motion.frame(5000);
    motion.sample(f,true,5000);
    CHECK(motion.motion()==gps_display::Motion::Driving);
    CHECK(std::abs(motion.frame(5000).point.lon-before_drive.point.lon)<1e-8);
    CHECK(motion.frame(5200).point.lon>before_drive.point.lon);
    CHECK(std::abs(motion.frame(5900).point.lon-motion.frame(8500).point.lon)<1e-10);
    CHECK(f.speed_kmph==100); // raw sample never mutated
    // A stale fix or a radio shutdown stops interpolation; the marker policy
    // independently retains the accepted position.
    motion.sample(f,true,10000);
    CHECK(!motion.frame(10000).valid);
    f.fix_ms=10100;motion.sample(f,true,10100);
    motion.sample(f,false,10200);CHECK(!motion.active());
    // A provider switch or an implausible jump does not animate across a region.
    f.fix_ms=11000;motion.sample(f,true,11000);
    f.external=true;f.external_max_age_ms=10000;f.lat=40;f.lon=10;f.fix_ms=11000;
    motion.sample(f,true,11000);
    CHECK(std::abs(motion.frame(11000).point.lat-40)<1e-8);
    f.lat=50;f.fix_ms=12000;motion.sample(f,true,12000);
    CHECK(std::abs(motion.frame(12000).point.lat-50)<1e-8);
    // Date-line crossing must use the short path; uptime wrap is unsigned.
    motion.reset();f.external=false;f.lat=0;f.lon=179.9999;f.fix_ms=UINT32_MAX-500;
    motion.sample(f,true,f.fix_ms);
    f.lon=-179.9999;f.fix_ms=499;motion.sample(f,true,499);
    CHECK(std::abs(motion.frame(650).point.lon)>179.9);
    CHECK(motion.frame(650).valid);
    // Invalid coordinates and weak/expired external fixes never synthesize a marker.
    f.lat=91;f.fix_ms=1000;motion.sample(f,true,1000);CHECK(!motion.active());
    f.lat=0;f.lon=0;f.external=true;f.external_max_age_ms=1000;f.fix_ms=2000;
    f.course_valid=false;motion.sample(f,true,2000);
    CHECK(motion.frame(2200).valid&&!motion.frame(2200).heading_valid);
    CHECK(std::abs(motion.frame(2900).point.lon)<1e-8);
    motion.sample(f,true,3000);CHECK(!motion.active());
    f.external=false;f.course_valid=true;f.course_deg=90;f.fix_ms=4000;
    f.accuracy_m=40;motion.sample(f,true,4000); // poor accuracy: no prediction
    CHECK(std::abs(motion.frame(4900).point.lon)<1e-8);
    // GPS marker grace is presentation-only, including with smoothing OFF.
    using gps_display::MarkerStyle;
    GpsSnapshot three;three.valid=true;three.satellites=3;three.lat=35;three.lon=-80;three.fix_ms=1000;
    CHECK(gps_display::marker_sample(three,1000)&&!three.navigation_ready(1000));
    motion.reset();motion.sample(three,true,1000);CHECK(motion.frame(1000).valid);
    CHECK(gps_display::marker_sample(three,8000)&&!gps_display::marker_sample(three,8001));
    CHECK(!gps_display::motion_sample(three,6000));
    CHECK(gps_display::marker_style(true,false,true,false,7000)==MarkerStyle::SolidRed);
    CHECK(gps_display::marker_style(true,false,true,false,7001)==MarkerStyle::HollowRed);
    three.satellites=2;CHECK(!gps_display::marker_sample(three,2000)&&!gps_display::explicit_no_fix(three));
    three.receiver_fix_known=true;three.receiver_quality=0;CHECK(gps_display::explicit_no_fix(three));
    CHECK(gps_display::marker_style(true,false,true,true,1)==MarkerStyle::HollowGrey);
    CHECK(gps_display::marker_style(false,false,true,true,1)==MarkerStyle::Hidden);
    CHECK(gps_display::marker_style(true,true,true,false,100)==MarkerStyle::HollowRed);
    CHECK(gps_display::marker_style(true,false,false,false,100)==MarkerStyle::HollowRed);
    char age[32];CHECK(!gps_display::marker_age_label(MarkerStyle::HollowRed,60000,age,sizeof(age)));
    CHECK(gps_display::marker_age_label(MarkerStyle::HollowRed,3000000,age,sizeof(age))&&!std::strcmp(age,"(50 mins ago)"));
    CHECK(gps_display::marker_age_label(MarkerStyle::HollowGrey,7200000,age,sizeof(age))&&!std::strcmp(age,"(2 hrs ago)"));
    CHECK(gps_display::marker_age_label(MarkerStyle::HollowRed,86400000,age,sizeof(age))&&!std::strcmp(age,"(1 day ago)"));
    CHECK(!gps_display::marker_age_label(MarkerStyle::SolidRed,3000000,age,sizeof(age)));
    CHECK(!gps_display::marker_age_label(MarkerStyle::HollowGrey,gps_display::unknown_age,age,sizeof(age)));
    char path[80];
    CHECK(maps::png_path({18,262143,262143},path,sizeof(path)));
    CHECK(!std::strcmp(path,"A:/map/18/262143/262143.png"));
    CHECK(maps::png_path({0,0,0},path,sizeof(path)));
    CHECK(!maps::png_path({19,0,0},path,sizeof(path))&&!path[0]);
    CHECK(!maps::png_path({2,-1,0},path,sizeof(path)));
    CHECK(!maps::png_path({2,0,4},path,sizeof(path)));
    CHECK(!maps::png_path({0,0,0},path,4)&&!path[0]);
    return 0;
}
