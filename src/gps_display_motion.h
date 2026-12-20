#pragma once
#include "gps_snapshot.h"
#include "gps_map_marker.h"
#include "map_geometry.h"
#include <algorithm>

// UI-only presentation. Never publish these coordinates as a GPS fix.
namespace gps_display {
using map_geometry::Coordinate;
enum class Motion : uint8_t { Stationary, Walking, Driving };
struct Frame {
    Coordinate point{};
    double heading=0;
    bool valid=false, heading_valid=false;
};
class MotionFilter {
    static constexpr double metres_per_degree=111195.0;
    static double lon_delta(double a,double b){return map_geometry::wrap_lon(b-a);}
    static double lon_scale(double lat){return metres_per_degree*std::max(0.087,std::cos(lat*map_geometry::pi/180.0));}
    static double distance(Coordinate a,Coordinate b){
        const double x=lon_delta(a.lon,b.lon)*lon_scale(a.lat),y=(b.lat-a.lat)*metres_per_degree;
        return std::sqrt(x*x+y*y);
    }
    static Coordinate blend(Coordinate a,Coordinate b,double t){
        return {a.lat+(b.lat-a.lat)*t,map_geometry::wrap_lon(a.lon+lon_delta(a.lon,b.lon)*t)};
    }
    static double angle(double h){const double a=map_geometry::wrap_lon(h);return a<0?a+360:a;}
    bool active_=false,external_=false,heading_valid_=false;
    uint32_t sample_ms_=0,start_ms_=0,duration_=1;
    Coordinate raw_{},from_{},target_{};
    double north_=0,east_=0,heading_from_=0,heading_target_=0;
    Motion motion_=Motion::Stationary;
public:
    void reset(){*this=MotionFilter{};}
    bool active() const{return active_;}
    Motion motion() const{return motion_;}
    bool external() const{return external_;}
    bool animating(uint32_t now) const{
        return active_&&(motion_!=Motion::Stationary||
            (uint32_t(now-start_ms_)<duration_&&(from_.lat!=target_.lat||from_.lon!=target_.lon)));
    }
    Frame frame(uint32_t now) const{
        Frame out;
        if(!active_)return out;
        const double t=std::min(1.0,double(uint32_t(now-start_ms_))/duration_);
        // A prediction is only a visual continuation, bounded in both time
        // and distance. Hold the endpoint instead of drifting indefinitely.
        const double horizon=std::min(0.75,double(uint32_t(now-sample_ms_))/1000.0);
        Coordinate predicted={std::max(-90.0,std::min(90.0,target_.lat+north_*horizon/metres_per_degree)),
            map_geometry::wrap_lon(target_.lon+east_*horizon/lon_scale(target_.lat))};
        out.point=blend(from_,predicted,t);
        out.valid=true;out.heading_valid=heading_valid_&&motion_!=Motion::Stationary;
        if(out.heading_valid)out.heading=angle(heading_from_+lon_delta(heading_from_,heading_target_)*t);
        return out;
    }
    void sample(const GpsSnapshot& f,bool live,uint32_t now){
        if(!live||!motion_sample(f,now)){reset();return;}
        if(active_&&external_==f.external&&sample_ms_==f.fix_ms)return;
        const Coordinate next{f.lat,f.lon};
        const bool same=active_&&external_==f.external;
        const uint32_t elapsed=uint32_t(f.fix_ms-sample_ms_);
        const double step=same?distance(raw_,next):0;
        const bool reported_speed=f.speed_valid&&std::isfinite(f.speed_kmph)&&f.speed_kmph>=0&&f.speed_kmph<=250;
        const double speed=reported_speed?f.speed_kmph/3.6:
            (same&&elapsed>=500&&elapsed<=5000?step*1000.0/elapsed:0);
        const double accuracy=f.accuracy_valid&&std::isfinite(f.accuracy_m)&&f.accuracy_m>0?
            std::min(30.0,double(f.accuracy_m)):8.0;
        const bool snap=!same||elapsed>5000||elapsed==0||
            step>std::max(60.0,accuracy*3+std::min(70.0,speed)*elapsed/1000.0*2);
        const Frame previous=frame(now);
        // Hysteresis prevents walking/standing classification oscillation.
        const double walk_threshold=motion_==Motion::Stationary?0.6:0.35;
        const double drive_threshold=motion_==Motion::Driving?2.5:3.5;
        const bool credible_motion=reported_speed||step>std::max(accuracy,3.0);
        const Motion mode=!credible_motion||speed<walk_threshold?Motion::Stationary:
            speed>=drive_threshold?Motion::Driving:Motion::Walking;
        const bool course=f.course_valid&&std::isfinite(f.course_deg)&&f.course_deg>=0&&f.course_deg<=360;
        from_=snap?next:previous.point;
        if(snap)target_=next;
        else if(mode==Motion::Stationary){
            // Ignore the small fix wander around a stopped position.
            if(distance(target_,next)>std::max(4.0,accuracy))target_=blend(target_,next,0.25);
        }else target_=blend(target_,next,mode==Motion::Driving?0.9:0.75);
        north_=east_=0;
        if(mode!=Motion::Stationary&&course&&reported_speed&&
           (!f.accuracy_valid||f.accuracy_m<=30)&&(!f.hdop_valid||f.hdop<=5)){
            const double radians=f.course_deg*map_geometry::pi/180.0;
            const double bounded=std::min(speed,50.0);
            north_=bounded*std::cos(radians);east_=bounded*std::sin(radians);
        }
        if(course&&mode!=Motion::Stationary){
            heading_target_=angle(f.course_deg);
            heading_from_=!snap&&previous.heading_valid?previous.heading:heading_target_;
            heading_valid_=true;
        }else if(snap||mode!=Motion::Stationary)heading_valid_=false;
        if(snap){from_=target_;duration_=1;}
        else duration_=mode==Motion::Driving?350:mode==Motion::Walking?650:900;
        raw_=next;sample_ms_=f.fix_ms;start_ms_=now;external_=f.external;active_=true;motion_=mode;
    }
};
static_assert(sizeof(MotionFilter)<=160,"GPS display filter must stay small");
constexpr uint32_t frame_ms=100;
constexpr uint32_t camera_ms=250;
}
