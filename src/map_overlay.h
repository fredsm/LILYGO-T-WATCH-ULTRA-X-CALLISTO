#pragma once
#include "map_gpx.h"
#include "track_projection.h"
namespace maps {
// Shared bounded geometry representation: lines, outline rings and waypoints.
// Polygon rings are marked boundary and must never be offered for navigation.
GpxStatus parse_geojson(const char* data,size_t size,GpxData& out);
GpxStatus parse_kml(const char* data,size_t size,GpxData& out);
GpxStatus load_overlay(const char* path,GpxData& out);
// Route overview is independent of the bounded timestamped display samples.
GpxStatus load_native_track(const char* path,GpxData& out,TrackGeometry* detail=nullptr,unsigned detail_budget=0,bool (*keep_going)()=nullptr,uint16_t source=0);
constexpr size_t overlay_text_limit=1024*1024;
}
