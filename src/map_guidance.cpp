#include "map_guidance.h"
namespace maps {
void update_guidance(Guidance& s,const RoutePoint* p,const float* d,unsigned n,map_geometry::Coordinate fix,bool reverse){
    auto r=route_progress(p,d,n,fix,reverse);
    s.progress=r;if(!r.valid){s.arrived=false;return;}
    if(r.off_route_m>35){s.on_samples=0;if(s.off_samples<3)++s.off_samples;if(s.off_samples>=3)s.off_route=true;}
    else if(r.off_route_m<20){s.off_samples=0;if(s.on_samples<2)++s.on_samples;if(s.on_samples>=2)s.off_route=false;}
    else{s.off_samples=s.on_samples=0;}
    s.disconnected=false;
    for(unsigned i=1;i<n;++i)if(p[i].starts_segment){s.disconnected=true;break;}
    s.arrived=!s.disconnected&&r.remaining_m<15&&r.off_route_m<20&&route_distance(fix,route_coordinate(p[reverse?0:n-1]))<20;
    if(s.off_route){
        // Aim toward the nearest point of the recorded route, not a fabricated path.
        auto near=route_progress(p,d,n,fix,reverse,0);
        r.ahead=near.nearest;r.bearing=near.bearing;s.progress=r;
    }
}
}
