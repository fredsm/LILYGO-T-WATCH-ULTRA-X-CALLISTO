#pragma once
#include "map_gpx.h"
#include "track_projection.h"
namespace maps {
// Shared bounded geometry representation: lines, outline rings and waypoints.
// Polygon rings are marked boundary and must never be offered for navigation.
GpxStatus parse_geojson(const char* data,size_t size,GpxData& out);
GpxStatus parse_kml(const char* data,size_t size,GpxData& out);
GpxStatus load_overlay(const char* path,GpxData& out);
// Native tracks keep a bounded route overview and, when admitted, all
// projected points for display without re-parsing or reprojecting on pan.
GpxStatus load_native_track(const char* path,GpxData& out,TrackGeometry* detail=nullptr,unsigned detail_budget=0,bool (*keep_going)()=nullptr);
constexpr size_t overlay_text_limit=1024*1024;
}
