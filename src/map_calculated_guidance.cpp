#include "map_calculated_guidance.h"
#include <algorithm>
#include <cmath>
namespace maps {
bool prepare_calculated_guidance(const CalculatedRoute& r,float* d){
    if(!d||r.count<2||r.count>routing_point_limit||r.maneuver_count>routing_maneuver_limit)return false;
    for(unsigned i=0;i<r.count;++i){
        auto& p=r.points[i];if(p.lat_e7<-900000000||p.lat_e7>900000000||p.lon_e7<-1800000000||p.lon_e7>1800000000||(i&&p.starts_segment))return false;
    }
    for(unsigned i=0;i<r.maneuver_count;++i)if(r.maneuvers[i].point_index>=r.count||(i&&r.maneuvers[i].point_index<r.maneuvers[i-1].point_index))return false;
    return route_distances(r.points,r.count,d);
}
bool update_calculated_guidance(CalculatedGuidance& s,const CalculatedRoute& r,const float* d,map_geometry::Coordinate fix){
    if(!d||r.count<2||r.count>routing_point_limit||r.maneuver_count>routing_maneuver_limit)return false;
    update_guidance(s.guidance,r.points,d,r.count,fix,false);
    const auto& p=s.guidance.progress;
    s.next_maneuver=-1;s.next_maneuver_m=0;
    if(!p.valid||p.total_m<=0){s.remaining_m=0;s.remaining_s=0;return false;}
    double fraction=std::max(0.0,std::min(1.0,p.remaining_m/p.total_m));
    s.remaining_m=s.guidance.arrived?0:r.distance_m*fraction;
    s.remaining_s=s.guidance.arrived?0:uint32_t(std::ceil(r.duration_s*fraction));
    if(!s.guidance.arrived&&!s.guidance.off_route){
        for(unsigned i=0;i<r.maneuver_count;++i){
            auto& m=r.maneuvers[i];if(m.point_index>=r.count)continue;
            if(m.type!=ManeuverType::Start&&d[m.point_index]+3>=p.along_m){s.next_maneuver=int(i);s.next_maneuver_m=std::max(0.0,double(d[m.point_index])-p.along_m);break;}
        }
    }
    return true;
}
}
