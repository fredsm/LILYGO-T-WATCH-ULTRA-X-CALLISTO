#include "map_overlay_view.h"
namespace maps {
unsigned overlay_segments(const OverlayScene& s,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,SegmentSink sink,void* ctx,int selected){
    if(!sink||!limit||w<=0||h<=0)return 0;unsigned emitted=0;
    // Selected route first when viewport density exceeds draw budget.
    for(unsigned pass=0;pass<2;++pass)for(unsigned j=0;j<s.line_count;++j){
        if((int(j)==selected)!=(pass==0))continue;
        auto& l=s.lines[j];if(l.first>s.count||l.count>s.count-l.first)continue;
        for(unsigned i=1;i<l.count;++i){
            auto& p=s.points[l.first+i];if(p.starts_segment)continue;
            auto a=map_geometry::screen_point(route_coordinate(s.points[l.first+i-1]),center,zoom,w,h);
            auto b=map_geometry::screen_point(route_coordinate(p),center,zoom,w,h);
            if(!map_geometry::clip_wrapped(a,b,zoom,w,h))continue;
            if(std::fabs(a.x-b.x)<1&&std::fabs(a.y-b.y)<1)continue;
            sink({a,b,l.boundary,j},ctx);if(++emitted==limit)return emitted;
        }
    }
    return emitted;
}
}
