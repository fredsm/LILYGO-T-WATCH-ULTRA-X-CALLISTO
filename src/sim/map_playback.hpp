#pragma once
#include "../map_route.h"
#include "mock/hardware.hpp"
#include <vector>
#include <cmath>
#include <algorithm>
namespace sim {
class MapPlayback {
    std::vector<maps::RoutePoint> points;
    unsigned segment=0;
    double along=0,speed=5;
    bool playing=false;
public:
    bool load(const maps::RoutePoint* p,unsigned n){
        if(!p||n<2||n>maps::route_point_limit)return false;
        for(unsigned i=0;i<n;++i)if((i&&p[i].starts_segment)||p[i].lat_e7<-900000000||p[i].lat_e7>900000000||p[i].lon_e7<-1800000000||p[i].lon_e7>1800000000)return false;
        points.assign(p,p+n);reset();return true;
    }
    bool ready()const{return points.size()>=2;}
    bool running()const{return playing;}
    void set_speed(double kmph){if(std::isfinite(kmph))speed=std::clamp(kmph,1.0,120.0);}
    void pause(){playing=false;hardware.gps_speed=0;}
    void reset(){pause();segment=0;along=0;if(ready()){auto c=maps::route_coordinate(points[0]);hardware.gps_lat=c.lat;hardware.gps_lon=c.lon;hardware.gps_course=0;}}
    void toggle(){if(playing){pause();return;}if(!ready())return;if(segment+1>=points.size())reset();playing=true;}
    void tick(uint32_t ms){
        if(!playing||!hardware.gps_fix||hardware.satellites<4){hardware.gps_speed=0;return;}
        double remaining=speed*ms/3600.0;
        while(segment+1<points.size()){
            auto a=maps::route_coordinate(points[segment]),b=maps::route_coordinate(points[segment+1]);
            double len=maps::route_distance(a,b);
            if(len<=0.001||along+remaining>=len){remaining=std::max(0.0,remaining-(len-along));++segment;along=0;hardware.gps_lat=b.lat;hardware.gps_lon=b.lon;continue;}
            along+=remaining;double t=along/len;hardware.gps_lat=a.lat+(b.lat-a.lat)*t;
            hardware.gps_lon=map_geometry::wrap_lon(a.lon+map_geometry::wrap_lon(b.lon-a.lon)*t);hardware.gps_speed=speed;
            double north=b.lat-a.lat,east=map_geometry::wrap_lon(b.lon-a.lon)*std::cos(hardware.gps_lat*map_geometry::pi/180);
            hardware.gps_course=std::fmod(std::atan2(east,north)*180/map_geometry::pi+360,360);return;
        }
        pause();
    }
};
inline MapPlayback map_playback;
inline void move_gps(double north,double east){
    map_playback.pause();hardware.gps_lat=std::clamp(hardware.gps_lat+north/111195.0,-89.999,89.999);
    double scale=111195.0*std::max(0.00001,std::cos(hardware.gps_lat*map_geometry::pi/180));
    hardware.gps_lon=map_geometry::wrap_lon(hardware.gps_lon+east/scale);
}
}
