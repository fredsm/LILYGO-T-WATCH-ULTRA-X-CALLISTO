#pragma once
#include "map_overlay_loader.h"
namespace maps {
struct OverlaySegment {map_geometry::Point a,b;bool boundary=false;unsigned line=0;bool recorded=false;};
using SegmentSink=void(*)(const OverlaySegment&,void*);
// Draw the newest visible segments first; never bridge separate track segments.
unsigned live_track_segments(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int width,int height,unsigned limit,SegmentSink sink,void* context);
// Most recent track first, preserving recorded segment breaks and dot spacing.
using DotSink=void(*)(map_geometry::Point,void*);
unsigned live_track_dots(const RoutePoint* points,unsigned count,map_geometry::Coordinate center,int zoom,int width,int height,unsigned limit,double spacing,DotSink sink,void* context,const TrackProjected* projected=nullptr,const TrackBounds* bounds=nullptr);
unsigned overlay_segments(const OverlayScene& scene,map_geometry::Coordinate center,int zoom,int width,int height,unsigned limit,SegmentSink sink,void* context,int selected=-1,bool show_tracks=true);
}
