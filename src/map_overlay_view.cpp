#include "map_overlay_view.h"
namespace maps {
unsigned live_track_segments(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,SegmentSink sink,void* ctx){
    if(!points||count<2||!sink||!limit||w<=0||h<=0||count>route_point_limit)return 0;
    unsigned emitted=0;
    // Recent trail remains visible when dense geometry reaches the draw budget.
    // Accumulate subpixel samples instead of dropping every slow-moving point
    // at overview zoom. Never carry the anchor across a segment boundary.
    TrackViewport viewport(center,zoom,w,h);auto anchor=viewport.screen(points[count-1]);
    for(unsigned i=count-1;i>0;--i){
        auto a=viewport.screen(points[i-1]);
        if(points[i].starts_segment){anchor=a;continue;}
        if(std::fabs(a.x-anchor.x)<1&&std::fabs(a.y-anchor.y)<1)continue;
        auto b=anchor;anchor=a;
        if(!map_geometry::clip_wrapped(a,b,zoom,w,h))continue;
        if(std::fabs(a.x-b.x)<1&&std::fabs(a.y-b.y)<1)continue;
        sink({a,b,false,0},ctx);if(++emitted==limit)break;
    }
    return emitted;
}
unsigned live_track_dots(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,double spacing,DotSink sink,void* ctx,const TrackProjected* projected,const TrackBounds* bounds){
    if(!points||count<2||count>route_point_limit||!sink||!limit||spacing<=0)return 0;
    unsigned budget=limit;double phase=0;TrackViewport viewport(center,zoom,w,h);
    auto screen=[&](unsigned i){return projected?viewport.screen(projected[i]):viewport.screen(points[i]);};
    auto a=screen(count-1);
    for(unsigned i=count-1;i>0&&budget;){
        if(bounds&&i/track_render_block!=0&&!viewport.visible(bounds[i/track_render_block])){
            i=(i/track_render_block)*track_render_block-1;a=screen(i);phase=0;continue;
        }
        auto b=screen(i-1);
        if(points[i].starts_segment)phase=0;
        else map_geometry::dotted_segment(a,b,zoom,w,h,spacing,phase,budget,[&](map_geometry::Point p){sink(p,ctx);});
        a=b;--i;
    }
    return limit-budget;
}
namespace {
// Lightweight screen-space simplification, applied only to recorded tracks.
// It preserves endpoints and real discontinuities, avoids collapsing a
// reversal, and keeps the span bounded even across long nearly straight runs.
unsigned track_pass(const TrackGeometry& g,const TrackViewport& v,unsigned limit,double tolerance,unsigned span_limit,SegmentSink sink,void* ctx,unsigned line){
    if(!g.points||g.count<2||!limit)return 0;
    unsigned emitted=0,span=0;bool active=false;map_geometry::Point anchor{},previous{};
    auto emit=[&](map_geometry::Point a,map_geometry::Point b){if(!map_geometry::clip_wrapped(a,b,v.zoom,v.width,v.height))return;
        if(std::fabs(a.x-b.x)<1&&std::fabs(a.y-b.y)<1)return;if(sink)sink({a,b,false,line,true},ctx);++emitted;};
    auto flush=[&](){if(active&&span&&emitted<limit)emit(anchor,previous);active=false;span=0;};
    const unsigned blocks=(g.count+track_render_block-1)/track_render_block;
    for(unsigned block=0;block<blocks&&emitted<limit;++block){
        if(g.bounds&&!v.visible(g.bounds[block])){flush();continue;}
        unsigned first=block*track_render_block,end=std::min(g.count,first+track_render_block);
        // The block includes the predecessor: if the previous block was
        // skipped, reconnect just its last point, never the skipped geometry.
        if(!active&&first){anchor=previous=v.screen(g.points[first-1]);active=true;}
        for(unsigned i=first;i<end&&emitted<limit;++i){
            auto b=v.screen(g.points[i]);
            if(!active||g.points[i].split()){flush();anchor=previous=b;active=true;continue;}
            if(b.x-previous.x>v.world/2)b.x-=v.world;else if(b.x-previous.x<-v.world/2)b.x+=v.world;
            const double dx=b.x-anchor.x,dy=b.y-anchor.y,px=previous.x-anchor.x,py=previous.y-anchor.y;
            const double length2=dx*dx+dy*dy,cross=px*dy-py*dx,dot=px*(b.x-previous.x)+py*(b.y-previous.y);
            bool small=length2<tolerance*tolerance;
            if(span&&((dot<0&&px*px+py*py>=1)||(!small&&(span>=span_limit||cross*cross>tolerance*tolerance*length2)))){emit(anchor,previous);anchor=previous;span=0;}
            previous=b;++span;
        }
    }
    flush();return emitted;
}
unsigned render_track(const TrackGeometry& g,const TrackViewport& v,unsigned limit,SegmentSink sink,void* ctx,unsigned line){
    if(!limit)return 0;
    // Adapt the display tolerance for dense views instead of abandoning the
    // later portion as soon as the initial line budget is exhausted.
    double tolerance=1.25;unsigned span=64;
    for(unsigned pass=0;pass<5;++pass){
        if(track_pass(g,v,limit+1,tolerance,span,nullptr,nullptr,line)<=limit)break;
        tolerance*=2;span*=2;
    }
    return track_pass(g,v,limit,tolerance,span,sink,ctx,line);
}
}
unsigned overlay_segments(const OverlayScene& s,map_geometry::Coordinate center,int zoom,int w,int h,unsigned limit,SegmentSink sink,void* ctx,int selected,bool show_tracks){
    if(!sink||!limit||w<=0||h<=0)return 0;unsigned emitted=0;TrackViewport viewport(center,zoom,w,h);
    unsigned recorded_lines=0;for(unsigned i=0;i<s.line_count;++i)if(s.lines[i].recorded&&(show_tracks||int(i)==selected))++recorded_lines;
    const unsigned track_limit=std::min(limit,768u);unsigned track_used=0;
    // Selected route first when viewport density exceeds draw budget.
    for(unsigned pass=0;pass<2;++pass)for(unsigned j=0;j<s.line_count;++j){
        if((int(j)==selected)!=(pass==0))continue;
        auto& l=s.lines[j];if(!show_tracks&&l.recorded&&int(j)!=selected)continue;if(l.first>s.count||l.count>s.count-l.first||l.count<2)continue;
        if(l.recorded&&s.tracks[j].points){
            unsigned share=recorded_lines?std::max(1u,(track_limit-track_used)/recorded_lines):0;if(recorded_lines)--recorded_lines;
            share=std::min(share,std::min(limit-emitted,track_limit-track_used));
            unsigned n=render_track(s.tracks[j],viewport,share,sink,ctx,j);emitted+=n;track_used+=n;if(emitted==limit)return emitted;continue;
        }
        if(l.recorded&&recorded_lines)--recorded_lines;
        auto a=viewport.screen(s.points[l.first]);
        for(unsigned i=1;i<l.count;++i){
            auto& p=s.points[l.first+i];auto b=viewport.screen(p);auto start=a;a=b;if(p.starts_segment)continue;
            if(!map_geometry::clip_wrapped(start,b,zoom,w,h))continue;
            if(std::fabs(start.x-b.x)<1&&std::fabs(start.y-b.y)<1)continue;
            sink({start,b,l.boundary,j,l.recorded},ctx);if(++emitted==limit)return emitted;
        }
    }
    return emitted;
}
}
