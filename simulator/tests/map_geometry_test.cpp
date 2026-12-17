#include "../../src/map_geometry.h"
#include "../../src/map_provider.h"
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace map_geometry;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(){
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
