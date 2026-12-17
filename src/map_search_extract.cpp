#include "map_search_extract.h"
#include "map_vector_tile.h"
#include "storage_manager.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
namespace maps {
namespace {
using namespace mvt;
bool named(Span s,const char* name){return s.size==std::strlen(name)&&!std::memcmp(s.data,name,s.size);}
bool any(Span s,std::initializer_list<const char*> names){for(auto n:names)if(named(s,n))return true;return false;}
bool any_text(const char* s,std::initializer_list<const char*> names){for(auto n:names)if(!std::strcmp(s,n))return true;return false;}
void get(const Layer& l,const Feature& f,char* out,size_t cap,std::initializer_list<const char*> keys){out[0]=0;for(auto k:keys)if(attribute_text(l,f,k,out,cap))return;}
void add(char* out,size_t cap,const char* text,const char* sep){if(!*text)return;size_t n=std::strlen(out),s=n?std::strlen(sep):0,t=std::strlen(text);if(n+s+1>=cap)return;size_t len=std::min(t,cap-n-s-1);if(len<t)while(len&&(uint8_t(text[len])&0xc0)==0x80)--len;if(!len)return;if(s)std::memcpy(out+n,sep,s);std::memcpy(out+n+s,text,len);out[n+s+len]=0;}
struct Geo {SearchHit hit;TileKey tile;unsigned extent;SearchExtractSink sink;void* ctx;bool ok=true,point=false,line=false,seen=false;double minx=0,maxx=0,miny=0,maxy=0,px=0,py=0,bx=0,by=0,best=-1;};
bool emit(Geo& g,double x,double y){
    if(x<0||y<0||x>g.extent||y>g.extent)return true;
    const double scale=double(uint64_t(1)<<g.tile.z),lon=(g.tile.x+x/g.extent)/scale*360-180;
    constexpr double pi=3.14159265358979323846;
    const double lat=std::atan(std::sinh(pi*(1-2*(g.tile.y+y/g.extent)/scale)))*180/pi;
    if(!route_point(lat,lon,g.hit.location.point))return false;return g.sink(g.hit,g.ctx);
}
bool clip(double x,double y,double dx,double dy,double extent,double& lo,double& hi){double p[]={-dx,dx,-dy,dy},q[]={x,extent-x,y,extent-y};for(unsigned i=0;i<4;++i){if(!p[i]){if(q[i]<0)return false;continue;}double t=q[i]/p[i];if(p[i]<0)lo=std::max(lo,t);else hi=std::min(hi,t);if(lo>hi)return false;}return true;}
bool geometry_point(Command cmd,int32_t ix,int32_t iy,void* context){
    auto& g=*static_cast<Geo*>(context);double x=ix,y=iy;if(cmd==Command::Close)return true;
    if(g.point)return emit(g,x,y);
    if(!g.seen){g.minx=g.maxx=x;g.miny=g.maxy=y;g.seen=true;}else{g.minx=std::min(g.minx,x);g.maxx=std::max(g.maxx,x);g.miny=std::min(g.miny,y);g.maxy=std::max(g.maxy,y);}
    if(g.line&&cmd==Command::Line){double lo=0,hi=1,dx=x-g.px,dy=y-g.py;if(clip(g.px,g.py,dx,dy,g.extent,lo,hi)){double d=(dx*dx+dy*dy)*(hi-lo)*(hi-lo);if(d>g.best){g.best=d;g.bx=g.px+dx*(lo+hi)/2;g.by=g.py+dy*(lo+hi)/2;}}}
    g.px=x;g.py=y;return true;
}
struct Context{TileKey tile;SearchExtractSink sink;void* user;};
bool feature(const Layer& l,const Feature& f,void* arg){
    auto& c=*static_cast<Context*>(arg);bool roads=any(l.name,{"transportation","transportation_name","road","roads","road_label","street","street_name","highway"});
    bool trails=any(l.name,{"trail","trails","path","paths"}),places=any(l.name,{"place","places","place_label","city","town","locality"});
    bool poi=any(l.name,{"poi","pois","mountain_peak","peak","building","buildings","park","parks","landuse","water_name","aeroway","amenity","shop"});
    bool addresses=any(l.name,{"address","addresses","housenumber","house_number","house_numbers"});
    Geo g{};g.tile=c.tile;g.extent=l.extent;g.sink=c.sink;g.ctx=c.user;g.hit.location.source=LocationSource::Map;
    char number[64]{},street[128]{},city[64]{},state[64]{},postal[32]{},category[64]{};
    get(l,f,number,sizeof(number),{"addr:housenumber","housenumber","house_number"});get(l,f,g.hit.address,sizeof(g.hit.address),{"addr:full","address"});bool explicit_address=*g.hit.address;
    if(!roads&&!trails&&!places&&!poi&&!addresses&&!*number&&!explicit_address)return true;
    get(l,f,g.hit.location.name,sizeof(g.hit.location.name),{"name:en","name_en","name"});get(l,f,category,sizeof(category),{"subclass","kind_detail","amenity","shop","class","highway","kind","tourism","leisure"});
    if(*number||explicit_address||addresses||poi){get(l,f,street,sizeof(street),{"addr:street","street","street_name"});if(!explicit_address){add(g.hit.address,sizeof(g.hit.address),number," ");add(g.hit.address,sizeof(g.hit.address),street," ");if(*g.hit.address){get(l,f,city,sizeof(city),{"addr:city","city","locality"});get(l,f,state,sizeof(state),{"addr:state","state","region"});get(l,f,postal,sizeof(postal),{"addr:postcode","postcode","postal_code","zip"});add(g.hit.address,sizeof(g.hit.address),city,", ");add(g.hit.address,sizeof(g.hit.address),state,", ");add(g.hit.address,sizeof(g.hit.address),postal,", ");}}}
    if(*number||explicit_address||addresses){g.hit.kind=poi&&*g.hit.location.name?SearchKind::Poi:SearchKind::Address;if(!*g.hit.location.name){add(g.hit.location.name,sizeof(g.hit.location.name),number," ");add(g.hit.location.name,sizeof(g.hit.location.name),street," ");if(!*g.hit.location.name)add(g.hit.location.name,sizeof(g.hit.location.name),g.hit.address,"");}}
    else if(trails||(roads&&any_text(category,{"path","footway","cycleway","track","steps","bridleway","trail"})))g.hit.kind=SearchKind::Trail;
    else if(roads)g.hit.kind=SearchKind::Street;else if(places)g.hit.kind=SearchKind::Place;else if(poi)g.hit.kind=SearchKind::Poi;else return true;
    if(!*g.hit.location.name&&(g.hit.kind==SearchKind::Street||g.hit.kind==SearchKind::Trail))get(l,f,g.hit.location.name,sizeof(g.hit.location.name),{"ref"});
    if(!*g.hit.location.name)return true;
    const char* categories[]={"place","street","address","poi","trail"};add(g.hit.category,sizeof(g.hit.category),*category?category:categories[unsigned(g.hit.kind)],"");
    g.point=f.type==Type::Point;g.line=f.type==Type::Line;
    if(!draw_validated(f,geometry_point,&g))return false;
    if(g.point)return true;if(g.line)return g.best<0||emit(g,g.bx,g.by);
    if(!g.seen||g.minx>g.extent||g.miny>g.extent||g.maxx<0||g.maxy<0)return true;
    return emit(g,(std::max(0.0,g.minx)+std::min(double(g.extent),g.maxx))/2,(std::max(0.0,g.miny)+std::min(double(g.extent),g.maxy))/2);
}
}
bool extract_search_tile(const uint8_t* bytes,size_t size,TileKey key,SearchExtractSink sink,void* context){
    if(!sink||key.z<0||key.z>31||key.x<0||key.y<0||uint64_t(key.x)>=(1ULL<<key.z)||uint64_t(key.y)>=(1ULL<<key.z))return false;
    auto* index=static_cast<mvt::AttributeIndex*>(storage_allocate(sizeof(mvt::AttributeIndex)));if(!index)return false;
    Context c{key,sink,context};bool ok=mvt::visit({bytes,size},feature,&c,index);std::free(index);return ok;
}
}
