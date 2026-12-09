#pragma once
#include <cstddef>
#include <cstdint>
namespace maps { namespace mvt {
// Borrowed byte spans; no allocation, no ownership transfer.
struct Span {const uint8_t* data=nullptr;size_t size=0;};
enum class Type:uint8_t {Unknown=0,Point=1,Line=2,Polygon=3};
struct Layer {Span name;uint32_t extent=4096,version=0;Span fields;};
struct Feature {uint64_t id=0;Type type=Type::Unknown;Span tags,geometry;};
enum class Command:uint8_t {Move=1,Line=2,Close=7};
using FeatureVisitor=bool(*)(const Layer&,const Feature&,void*);
using GeometryVisitor=bool(*)(Command,int32_t,int32_t,void*);
// Validate all geometry commands before emitting any events for this feature.
bool geometry(const Feature& feature,GeometryVisitor visitor,void* context);
// Resolve a string attribute by key; returned span borrows tile storage.
Span attribute(const Layer& layer,const Feature& feature,const char* key);
bool visit(Span tile,FeatureVisitor visitor,void* context);
}}
