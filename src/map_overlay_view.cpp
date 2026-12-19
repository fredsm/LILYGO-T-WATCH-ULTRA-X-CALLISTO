#include "map_overlay_view.h"
namespace maps {
unsigned live_track_segments(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,SegmentSink sink,void* ctx){
    if(!points||count<2||!sink||!limit||w<=0||h<=0||count>route_point_limit)return 0;
    unsigned emitted=0;
    // Recent trail remains visible when dense geometry reaches the draw budget.
    // Accumulate subpixel samples instead of dropping every slow-moving point
    // at overview zoom. Never carry the anchor across a segment boundary.
    auto anchor=map_geometry::screen_point(route_coordinate(points[count-1]),center,zoom,w,h);
    for(unsigned i=count-1;i>0;--i){
        auto a=map_geometry::screen_point(route_coordinate(points[i-1]),center,zoom,w,h);
        if(points[i].starts_segment){anchor=a;continue;}
        if(std::fabs(a.x-anchor.x)<1&&std::fabs(a.y-anchor.y)<1)continue;
        auto b=anchor;anchor=a;
        if(!map_geometry::clip_wrapped(a,b,zoom,w,h))continue;
        if(std::fabs(a.x-b.x)<1&&std::fabs(a.y-b.y)<1)continue;
        sink({a,b,false,0},ctx);if(++emitted==limit)break;
    }
    return emitted;
}
unsigned live_track_dots(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,double spacing,DotSink sink,void* ctx){
    if(!points||count<2||count>route_point_limit||!sink||!limit||spacing<=0)return 0;
    unsigned budget=limit;double phase=0;
    auto a=map_geometry::screen_point(route_coordinate(points[count-1]),center,zoom,w,h);
    for(unsigned i=count-1;i>0&&budget;--i){
        auto b=map_geometry::screen_point(route_coordinate(points[i-1]),center,zoom,w,h);
        if(points[i].starts_segment)phase=0;
        else map_geometry::dotted_segment(a,b,zoom,w,h,spacing,phase,budget,[&](map_geometry::Point p){sink(p,ctx);});
        a=b;
    }
    return limit-budget;
}
unsigned overlay_segments(const OverlayScene& s,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,SegmentSink sink,void* ctx,int selected,bool show_tracks){
    if(!sink||!limit||w<=0||h<=0)return 0;unsigned emitted=0;
    // Selected route first when viewport density exceeds draw budget.
    for(unsigned pass=0;pass<2;++pass)for(unsigned j=0;j<s.line_count;++j){
        if((int(j)==selected)!=(pass==0))continue;
        auto& l=s.lines[j];if(!show_tracks&&l.recorded&&int(j)!=selected)continue;if(l.first>s.count||l.count>s.count-l.first)continue;
        for(unsigned i=1;i<l.count;++i){
            auto& p=s.points[l.first+i];if(p.starts_segment)continue;
            auto a=map_geometry::screen_point(route_coordinate(s.points[l.first+i-1]),center,zoom,w,h);
            auto b=map_geometry::screen_point(route_coordinate(p),center,zoom,w,h);
            if(!map_geometry::clip_wrapped(a,b,zoom,w,h))continue;
            if(std::fabs(a.x-b.x)<1&&std::fabs(a.y-b.y)<1)continue;
            sink({a,b,l.boundary,j,l.recorded},ctx);if(++emitted==limit)return emitted;
        }
    }
    return emitted;
}
}
