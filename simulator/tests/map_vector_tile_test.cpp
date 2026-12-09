#include "../../src/map_vector_tile.h"
#include <cstdio>
#include <cstring>
using namespace maps::mvt;
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
struct Result{int features=0,points=0;int32_t x=0,y=0;};
static bool point(Command,int32_t x,int32_t y,void* ctx){auto& r=*static_cast<Result*>(ctx);++r.points;r.x=x;r.y=y;return true;}
static bool feature(const Layer& l,const Feature& f,void* ctx){
    auto& r=*static_cast<Result*>(ctx);++r.features;
    return l.extent==4096&&l.version==2&&l.name.size==4&&!std::memcmp(l.name.data,"road",4)&&f.type==Type::Line&&geometry(f,point,ctx);
}
int main(){
    const uint8_t tile[]={0x1a,23,0x0a,4,'r','o','a','d',0x12,10,0x18,2,0x22,6,9,20,40,10,6,3,0x28,0x80,0x20,0x78,2};
    Result r;CHECK(visit({tile,sizeof(tile)},feature,&r));CHECK(r.features==1&&r.points==2&&r.x==13&&r.y==18);
    CHECK(!visit({tile,sizeof(tile)-1},nullptr,nullptr));
    const uint8_t polygon[]={9,0,0,18,20,0,0,20,15};
    Feature f;f.type=Type::Polygon;f.geometry={polygon,sizeof(polygon)};CHECK(geometry(f,nullptr,nullptr));
    f.geometry.size--;CHECK(!geometry(f,nullptr,nullptr));
    const uint8_t bad[]={10,2,2};f.type=Type::Line;f.geometry={bad,sizeof(bad)};CHECK(!geometry(f,nullptr,nullptr));
    const uint8_t pointdata[]={17,2,4,1,1};f.type=Type::Point;f.geometry={pointdata,sizeof(pointdata)};CHECK(geometry(f,nullptr,nullptr));
    const uint8_t overflow[]={9,255,255,255,255,31,0};f.geometry={overflow,sizeof(overflow)};CHECK(!geometry(f,nullptr,nullptr));
    return 0;
}
