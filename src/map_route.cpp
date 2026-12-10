#include "map_route.h"
#include <cmath>
#include <algorithm>
namespace maps {
namespace {
constexpr double rad=map_geometry::pi/180.0,earth=6371008.8;
bool valid(map_geometry::Coordinate c){return std::isfinite(c.lat)&&std::isfinite(c.lon)&&std::fabs(c.lat)<=90&&std::fabs(c.lon)<=180;}
double bearing(map_geometry::Coordinate a,map_geometry::Coordinate b){
    double p=a.lat*rad,q=b.lat*rad,d=map_geometry::wrap_lon(b.lon-a.lon)*rad;
    double v=std::atan2(std::sin(d)*std::cos(q),std::cos(p)*std::sin(q)-std::sin(p)*std::cos(q)*std::cos(d))/rad;
    return std::fmod(v+360,360);
}
map_geometry::Coordinate interpolate(map_geometry::Coordinate a,map_geometry::Coordinate b,double t){
    return {a.lat+(b.lat-a.lat)*t,map_geometry::wrap_lon(a.lon+map_geometry::wrap_lon(b.lon-a.lon)*t)};
}
}
bool route_point(double lat,double lon,RoutePoint& out){
    if(!valid({lat,lon}))return false;
    out={int32_t(std::llround(lat*1e7)),int32_t(std::llround(lon*1e7)),false};return true;
}
map_geometry::Coordinate route_coordinate(const RoutePoint& p){return {p.lat_e7/1e7,p.lon_e7/1e7};}
double route_distance(map_geometry::Coordinate a,map_geometry::Coordinate b){
    if(!valid(a)||!valid(b))return 0;
    double p=a.lat*rad,q=b.lat*rad,d=(q-p)*0.5,l=map_geometry::wrap_lon(b.lon-a.lon)*rad*0.5;
    double h=std::sin(d)*std::sin(d)+std::cos(p)*std::cos(q)*std::sin(l)*std::sin(l);
    return 2*earth*std::asin(std::sqrt(std::max(0.0,std::min(1.0,h))));
}
bool route_distances(const RoutePoint* p,unsigned n,float* cumulative){
    if(!p||!cumulative||n<2||n>route_point_limit)return false;
    double total=0;cumulative[0]=0;
    if(!valid(route_coordinate(p[0])))return false;
    for(unsigned i=1;i<n;++i){
        auto b=route_coordinate(p[i]);if(!valid(b))return false;
        if(!p[i].starts_segment)total+=route_distance(route_coordinate(p[i-1]),b);
        cumulative[i]=float(total);
    }
    return total>0;
}
RouteProgress route_progress(const RoutePoint* p,const float* cumulative,unsigned n,map_geometry::Coordinate fix,bool reverse,double lookahead){
    RouteProgress r;if(!p||!cumulative||n<2||n>route_point_limit||!valid(fix)||!std::isfinite(lookahead)||lookahead<0)return r;
    double best=1e100;
    for(unsigned i=1;i<n;++i){
        if(p[i].starts_segment)continue;
        auto a=route_coordinate(p[i-1]),b=route_coordinate(p[i]);
        if(!valid(a)||!valid(b))continue;
        // Project locally around the segment, with wrapped longitude.
        const double scale=std::max(1e-6,std::cos((a.lat+b.lat)*0.5*rad));
        double dx=map_geometry::wrap_lon(b.lon-a.lon)*scale,dy=b.lat-a.lat;
        double fx=map_geometry::wrap_lon(fix.lon-a.lon)*scale,fy=fix.lat-a.lat;
        double len=dx*dx+dy*dy;if(len<1e-18)continue;
        double t=std::max(0.0,std::min(1.0,(fx*dx+fy*dy)/len));
        auto nearest=interpolate(a,b,t);double distance=route_distance(fix,nearest);
        if(distance<best){best=distance;r.valid=true;r.segment=i-1;r.fraction=t;r.nearest=nearest;}
    }
    if(!r.valid)return r;
    unsigned i=r.segment;
    r.total_m=cumulative[n-1];
    double along=cumulative[i]+(cumulative[i+1]-cumulative[i])*r.fraction;
    r.along_m=reverse?r.total_m-along:along;r.remaining_m=r.total_m-r.along_m;r.off_route_m=best;
    double target=reverse?std::max(0.0,along-lookahead):std::min(r.total_m,along+lookahead);
    // Do not guide across a discontinuity between independent track segments.
    if(reverse){while(i>0&&target<cumulative[i]&&!p[i].starts_segment)--i;}
    else{while(i+2<n&&target>cumulative[i+1]&&!p[i+2].starts_segment)++i;}
    double length=cumulative[i+1]-cumulative[i];
    double t=length>0?std::max(0.0,std::min(1.0,(target-cumulative[i])/length)):0;
    r.ahead=interpolate(route_coordinate(p[i]),route_coordinate(p[i+1]),t);
    r.bearing=bearing(fix,r.ahead);return r;
}
}
