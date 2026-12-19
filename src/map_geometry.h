#pragma once
#include <cmath>

namespace map_geometry {
constexpr double pi=3.14159265358979323846;
constexpr double max_lat=85.0511287798066;
constexpr int tile_size=256;
struct Point {double x,y;};
struct Coordinate {double lat,lon;};
inline double clamp_lat(double lat){return std::fmax(-max_lat,std::fmin(max_lat,lat));}
inline double wrap_lon(double lon){
    double r=std::fmod(lon+180.0,360.0);if(r<0)r+=360.0;return r-180.0;
}
inline double world_size(int zoom){return std::ldexp(double(tile_size),zoom);}
inline Point project(Coordinate c,int zoom){
    const double w=world_size(zoom), lat=clamp_lat(c.lat)*pi/180.0;
    return {(wrap_lon(c.lon)+180.0)/360.0*w,
            std::fmax(0.0,std::fmin(w-1e-7,(1.0-std::asinh(std::tan(lat))/pi)*0.5*w))};
}
// Same integer world pixel implies identical tile placement at this zoom.
inline bool same_view_pixel(Point a,Point b){
    return std::floor(a.x)==std::floor(b.x)&&std::floor(a.y)==std::floor(b.y);
}
inline Coordinate unproject(Point p,int zoom){
    const double w=world_size(zoom);
    p.y=std::fmax(0.0,std::fmin(w,p.y));
    return {clamp_lat(std::atan(std::sinh(pi*(1-2*p.y/w)))*180.0/pi),wrap_lon(p.x/w*360.0-180.0)};
}
// Bounded history viewport: retain only the projected envelope, handling
// ordinary antimeridian crossings relative to the first selected point.
struct FitBounds {
    unsigned count=0;double anchor=0,minx=0,maxx=0,miny=0,maxy=0;
    void add(Point p){if(!std::isfinite(p.x)||!std::isfinite(p.y))return;
        if(!count++){anchor=minx=maxx=p.x;miny=maxy=p.y;return;}
        if(p.x-anchor>128)p.x-=256;else if(p.x-anchor<-128)p.x+=256;
        minx=std::fmin(minx,p.x);maxx=std::fmax(maxx,p.x);miny=std::fmin(miny,p.y);maxy=std::fmax(maxy,p.y);
    }
    Coordinate center() const{return unproject({(minx+maxx)/2,(miny+maxy)/2},0);}
    int zoom(int minimum,int maximum,unsigned available,int width,int height) const{
        if(!count||minimum<0||maximum>30||minimum>maximum||width<=0||height<=0)return minimum;
        for(int z=maximum;z>=minimum;--z){if(available&&!(available&(1u<<z)))continue;
            if(std::ldexp(maxx-minx,z)<=width&&std::ldexp(maxy-miny,z)<=height)return z;}
        return minimum;
    }
};
inline Point screen_point(Coordinate c,Coordinate center,int zoom,double width,double height){
    const auto p=project(c,zoom), m=project(center,zoom);
    const double w=world_size(zoom);
    double dx=p.x-m.x;
    if(dx>w/2)dx-=w;else if(dx<-w/2)dx+=w;
    return {width/2+dx,height/2+p.y-m.y};
}
inline Coordinate at_screen(Point p,Coordinate center,int zoom,double width,double height){
    auto m=project(center,zoom);
    return unproject({m.x+p.x-width/2,m.y+p.y-height/2},zoom);
}
// Preserve a map coordinate as the fingers move and/or change zoom.
inline Coordinate move_anchor(Coordinate center,Point before,Point after,int from,int to,double width,double height){
    const auto fixed=at_screen(before,center,from,width,height);
    return at_screen({width-after.x,height-after.y},fixed,to,width,height);
}
inline Coordinate zoom_center(Coordinate center,Point anchor,int from,int to,double width,double height){
    return move_anchor(center,anchor,anchor,from,to,width,height);
}
struct Pinch {
    double baseline=0;Point midpoint{};
    int sample(Point a,Point b){
        const double dx=a.x-b.x,dy=a.y-b.y;
        const double span=std::sqrt(dx*dx+dy*dy);
        if(span<24){*this={};return 0;}
        const Point mid{(a.x+b.x)/2,(a.y+b.y)/2};
        if(!baseline){baseline=span;midpoint=mid;return 0;}
        // Both a ratio and a physical travel threshold reject small jitter.
        int step=0;
        if(std::abs(span-baseline)>=20&&!(span<baseline*1.35&&baseline<span*1.35)){
            step=span>baseline?1:-1;baseline=span;
        }
        // Accumulate midpoint motion rather than discarding subpixel samples.
        if(step||std::abs(mid.x-midpoint.x)>=2||std::abs(mid.y-midpoint.y)>=2)midpoint=mid;
        return step;
    }
};
// Clip a segment before passing its coordinates to LVGL (distant points can
// be millions of pixels off-screen at street zoom).
inline bool clip(Point& a,Point& b,double width,double height){
    const double dx=b.x-a.x,dy=b.y-a.y;
    double lo=0,hi=1;
    const double p[]={-dx,dx,-dy,dy};
    const double q[]={a.x,width-1-a.x,a.y,height-1-a.y};
    for(int i=0;i<4;++i){
        if(p[i]==0){if(q[i]<0)return false;continue;}
        double t=q[i]/p[i];
        if(p[i]<0)lo=std::fmax(lo,t);else hi=std::fmin(hi,t);
        if(lo>hi)return false;
    }
    const Point start=a;
    // Clamp roundoff at the viewport boundaries before converting to pixels.
    auto bounded=[&](double t){
        return Point{std::fmax(0.0,std::fmin(width-1,start.x+t*dx)),
                     std::fmax(0.0,std::fmin(height-1,start.y+t*dy))};
    };
    a=bounded(lo);b=bounded(hi);
    return true;
}
// Select the short wrapped segment, then test nearby world copies.
inline bool clip_wrapped(Point& a,Point& b,int zoom,double width,double height){
    const double w=world_size(zoom);
    if(b.x-a.x>w/2)b.x-=w;else if(b.x-a.x<-w/2)b.x+=w;
    for(int shift=-1;shift<=1;shift++){
        Point c{a.x+shift*w,a.y},d{b.x+shift*w,b.y};
        if(clip(c,d,width,height)){a=c;b=d;return true;}
    }
    return false;
}
// Screen-space dot spacing across consecutive segments, including subpixel
// samples. Clip before emitting so even world-spanning paths have bounded cost.
// phase is distance to the next dot; reset it at a real data segment break.
template<class Sink> inline void dotted_segment(Point a,Point b,int zoom,int width,int height,double spacing,double& phase,unsigned& budget,Sink sink){
    if(!budget||spacing<=0||width<=0||height<=0)return;
    const double world=world_size(zoom);
    if(b.x-a.x>world/2)b.x-=world;else if(b.x-a.x<-world/2)b.x+=world;
    const double dx=b.x-a.x,dy=b.y-a.y,len=std::hypot(dx,dy);
    if(!std::isfinite(len)||len<1e-9)return;
    for(int shift=-1;shift<=1&&budget;++shift){
        Point start{a.x+shift*world,a.y},end{b.x+shift*world,b.y},c=start,d=end;
        if(!clip(c,d,width,height))continue;
        const double lo=std::hypot(c.x-start.x,c.y-start.y),hi=std::hypot(d.x-start.x,d.y-start.y);
        double pos=phase;if(pos<lo)pos+=std::ceil((lo-pos)/spacing)*spacing;
        for(;pos<=hi&&pos<len&&budget;pos+=spacing){sink(Point{start.x+dx*pos/len,start.y+dy*pos/len});--budget;}
    }
    phase=std::fmod(phase-len,spacing);if(phase<0)phase+=spacing;
}
inline const char* cardinal(double bearing){
    static const char* const names[]={"N","NE","E","SE","S","SW","W","NW"};
    return names[int(std::floor((wrap_lon(bearing)+360+22.5)/45.0))%8];
}
}
