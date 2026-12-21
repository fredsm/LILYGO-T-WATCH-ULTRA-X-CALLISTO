#pragma once
#include "map_route.h"
#include "map_sampling.h"
#include <cstdint>
#include <cstdlib>
#include <algorithm>

namespace maps {
// Fixed world-space projection. X uses a full 32-bit wrapped world; Y uses
// 31 bits and its high bit carries the segment break. At zoom 18 this is
// still subpixel precision. The original E7 track remains authoritative.
struct TrackProjected {uint32_t x=0,y_flags=0;bool split()const{return y_flags>>31;}uint32_t y()const{return y_flags&0x7fffffffu;}};
static_assert(sizeof(TrackProjected)==8,"Projected track point size");
inline TrackProjected track_project(const RoutePoint& p){auto w=map_geometry::project(route_coordinate(p),0);return {uint32_t(w.x*16777216.0),uint32_t(w.y*8388608.0)|(p.starts_segment?0x80000000u:0u)};}
inline map_geometry::Point track_world(const TrackProjected& p){return {double(p.x)/16777216.0,double(p.y())/8388608.0};}
constexpr unsigned track_render_block=64,track_render_budget=sampling::map_budget;
struct TrackBounds {uint32_t x0=0,x1=0,y0=0,y1=0;};
// Exact UTC bounds are gathered before first-level thinning. Only manually
// confirmed pause intervals need storage; ordinary tracks allocate none.
struct PauseRange {uint32_t begin=0,end=0;};
struct TrackTiming {
    static constexpr unsigned pause_limit=64;
    uint32_t first=0,last=0;
    PauseRange* pauses=nullptr;uint16_t count=0,capacity=0;bool limited=false;
    void observe(uint32_t utc){if(!utc||!track_format::time_valid(utc))return;if(!first||utc<first)first=utc;last=std::max(last,utc);}
    void normalize(){
        if(!count)return;
        std::sort(pauses,pauses+count,[](const PauseRange& a,const PauseRange& b){return a.begin<b.begin;});
        unsigned n=0;for(unsigned i=0;i<count;++i){auto p=pauses[i];p.begin=std::max(p.begin,first);p.end=std::min(p.end,last);if(p.begin>=p.end)continue;
            if(n&&p.begin<=pauses[n-1].end)pauses[n-1].end=std::max(pauses[n-1].end,p.end);else pauses[n++]=p;}
        count=uint16_t(n);
    }
};
struct TrackGeometry {sampling::Point* points=nullptr;TrackBounds* bounds=nullptr;unsigned count=0,capacity=0,original_count=0;TrackTiming timing{};};
inline void track_geometry_release(TrackGeometry& g){std::free(g.points);std::free(g.bounds);std::free(g.timing.pauses);g={};}
// Each block includes the preceding endpoint so skipping a distant block
// cannot discard a segment crossing into the visible region.
inline TrackBounds track_bounds(const TrackProjected* points,unsigned count,unsigned block){
    unsigned first=block*track_render_block,end=std::min(count,first+track_render_block);if(first)--first;
    TrackBounds b{points[first].x,points[first].x,points[first].y(),points[first].y()};
    for(unsigned i=first+1;i<end;++i){const auto& p=points[i];b.x0=std::min(b.x0,p.x);b.x1=std::max(b.x1,p.x);b.y0=std::min(b.y0,p.y());b.y1=std::max(b.y1,p.y());}return b;
}
inline TrackBounds track_bounds(const sampling::Point* points,unsigned count,unsigned block){
    unsigned first=block*track_render_block,end=std::min(count,first+track_render_block);if(first)--first;
    TrackBounds b{points[first].x,points[first].x,points[first].y,points[first].y};
    for(unsigned i=first+1;i<end;++i){const auto& p=points[i];b.x0=std::min(b.x0,p.x);b.x1=std::max(b.x1,p.x);b.y0=std::min(b.y0,p.y);b.y1=std::max(b.y1,p.y);}return b;
}
struct TrackViewport {
    double cx,cy,scale,world,width,height;int zoom;
    TrackViewport(map_geometry::Coordinate center,int z,int w,int h):scale(std::ldexp(1.0,z)),world(256*scale),width(w),height(h),zoom(z){auto p=map_geometry::project(center,0);cx=p.x*scale;cy=p.y*scale;}
    map_geometry::Point screen(map_geometry::Point p)const{double dx=p.x*scale-cx;if(dx>world/2)dx-=world;else if(dx<-world/2)dx+=world;return {width/2+dx,height/2+p.y*scale-cy};}
    map_geometry::Point screen(const TrackProjected& p)const{return screen(track_world(p));}
    map_geometry::Point screen(const sampling::Point& p)const{return screen(p.world());}
    map_geometry::Point screen(const RoutePoint& p)const{return screen(map_geometry::project(route_coordinate(p),0));}
    bool visible(const TrackBounds& b)const{
        const double ys=scale/8388608.0,xs=scale/16777216.0;
        double top=cy-height/2-4,bottom=cy+height/2+4;
        if(b.y1*ys<top||b.y0*ys>bottom)return false;
        // A large span can include a short antimeridian crossing. Be
        // conservative rather than incorrectly rejecting one world copy.
        if(b.x1-b.x0>0x80000000u)return true;
        double left=cx-width/2-4,right=cx+width/2+4;
        for(int shift=-1;shift<=1;++shift){double dx=shift*world;if(b.x1*xs+dx>=left&&b.x0*xs+dx<=right)return true;}return false;
    }
};
}
