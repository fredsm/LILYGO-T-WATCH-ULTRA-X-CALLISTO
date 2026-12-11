#include "map_native_maneuvers.h"
#include <cmath>
#include <cstdio>
namespace maps {
namespace {
constexpr double rad=map_geometry::pi/180.0;
constexpr double min_leg_m=8.0,look_m=15.0,merge_m=20.0;
constexpr unsigned window_limit=64;
bool stopped(RoutingCancel fn,void* ctx){return fn&&fn(ctx);}
double bearing(map_geometry::Coordinate a,map_geometry::Coordinate b){
    double x=a.lat*rad,y=b.lat*rad,d=map_geometry::wrap_lon(b.lon-a.lon)*rad;
    return std::atan2(std::sin(d)*std::cos(y),std::cos(x)*std::sin(y)-std::sin(x)*std::cos(y)*std::cos(d))/rad;
}
double distance(const CalculatedRoute& r,unsigned a,unsigned b){
    return route_distance(route_coordinate(r.points[a]),route_coordinate(r.points[b]));
}
struct Candidate {unsigned index=0;double angle=0;bool valid=false;};
ManeuverType classify(double angle){
    double a=std::fabs(angle);
    if(a>=150)return ManeuverType::UTurn;
    if(a>=65)return angle>0?ManeuverType::Right:ManeuverType::Left;
    return angle>0?ManeuverType::SlightRight:ManeuverType::SlightLeft;
}
const char* instruction(ManeuverType t){
    switch(t){
    case ManeuverType::Start:return "Start on route";
    case ManeuverType::Arrive:return "Arrive at route end";
    case ManeuverType::Left:return "Turn left";
    case ManeuverType::Right:return "Turn right";
    case ManeuverType::SlightLeft:return "Bear left";
    case ManeuverType::SlightRight:return "Bear right";
    case ManeuverType::UTurn:return "Route doubles back";
    default:return "Continue";
    }
}
void append(CalculatedRoute& r,unsigned index,ManeuverType type){
    auto& m=r.maneuvers[r.maneuver_count++];m={};m.point_index=uint16_t(index);m.type=type;
    std::snprintf(m.instruction,sizeof(m.instruction),"%s",instruction(type));
}
// Use the closest sufficiently separated point on each side. Distance
// windows suppress short GPS/graph digitization noise, and the point cap
// bounds work even when thousands of vertices share one coordinate.
bool anchor(const CalculatedRoute& r,unsigned i,int direction,unsigned& out){
    out=i;double best=0;
    for(unsigned n=1;n<=window_limit;++n){
        int j=int(i)+direction*int(n);if(j<0||j>=int(r.count))break;
        double d=distance(r,i,unsigned(j));if(d>best){best=d;out=unsigned(j);}
        if(d>=look_m)break;
    }
    return best>=min_leg_m;
}
}
bool generate_native_maneuvers(CalculatedRoute& r,RoutingCancel cancel,void* ctx){
    r.maneuver_count=0;
    if(r.engine!=RouteEngine::Native||r.count<2||r.count>routing_point_limit)return false;
    for(unsigned i=0;i<r.count;++i){
        auto& p=r.points[i];
        if((i&31u)==0&&stopped(cancel,ctx))return false;
        if(p.lat_e7<-900000000||p.lat_e7>900000000||p.lon_e7<-1800000000||p.lon_e7>1800000000||(i&&p.starts_segment))return false;
    }
    append(r,0,ManeuverType::Start);
    Candidate pending;double since=0;
    auto flush=[&](){if(pending.valid&&r.maneuver_count<routing_maneuver_limit-1)append(r,pending.index,classify(pending.angle));pending.valid=false;since=0;};
    for(unsigned i=1;i+1<r.count;++i){
        if(stopped(cancel,ctx)){r.maneuver_count=0;return false;}
        if(r.maneuver_count>=routing_maneuver_limit-1)break; // reserve arrival
        if(pending.valid){since+=distance(r,i-1,i);if(since>=merge_m)flush();}
        // Skip coincident vertices; anchor lengths below 8 m are ambiguous.
        if(distance(r,i-1,i)<0.05)continue;
        unsigned before,after;
        if(!anchor(r,i,-1,before)||!anchor(r,i,1,after))continue;
        auto a=route_coordinate(r.points[before]),b=route_coordinate(r.points[i]),c=route_coordinate(r.points[after]);
        // At the vertex, reverse the outbound bearing toward the prior
        // anchor to obtain the arriving heading (also at high latitudes).
        double angle=map_geometry::wrap_lon(bearing(b,c)-bearing(b,a)-180.0);
        if(std::fabs(angle)<35.0)continue;
        if(!pending.valid){pending={i,angle,true};since=0;}
        else if((angle>0)==(pending.angle>0)){
            if(std::fabs(angle)>std::fabs(pending.angle)){pending={i,angle,true};since=0;}
        }else{flush();pending={i,angle,true};}
    }
    flush();
    if(stopped(cancel,ctx)){r.maneuver_count=0;return false;}
    append(r,r.count-1,ManeuverType::Arrive);return true;
}
}
