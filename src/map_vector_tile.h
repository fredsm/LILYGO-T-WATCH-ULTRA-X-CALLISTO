#pragma once
#include <cstddef>
#include <cstdint>
namespace maps { namespace mvt {
// Borrowed byte spans; no allocation, no ownership transfer.
struct Span {const uint8_t* data=nullptr;size_t size=0;};
enum class Type:uint8_t {Unknown=0,Point=1,Line=2,Polygon=3};
// Optional worker scratch. Reused for each layer, valid only in its visitor.
// One checkpoint per 16 values avoids repeated scans across all features.
struct AttributeIndex {
    static constexpr unsigned stride=16,blocks=1024;
    uint32_t offsets[blocks];
    uint32_t count,road_class,highway,name,english,english_alt;
};
struct Layer {Span name;uint32_t extent=4096,version=0;Span fields;const AttributeIndex* index=nullptr;};
struct Feature {uint64_t id=0;Type type=Type::Unknown;Span tags,geometry;};
enum class Command:uint8_t {Move=1,Line=2,Close=7};
using FeatureVisitor=bool(*)(const Layer&,const Feature&,void*);
using GeometryVisitor=bool(*)(Command,int32_t,int32_t,void*);
// Validate all geometry commands before emitting any events for this feature.
bool geometry(const Feature& feature,GeometryVisitor visitor,void* context);
// Resolve a string attribute by key; returned span borrows tile storage.
Span attribute(const Layer& layer,const Feature& feature,const char* key);
// Search extraction also accepts integer-valued attributes, such as house numbers.
bool attribute_text(const Layer&,const Feature&,const char* key,char* out,size_t capacity);
bool visit(Span tile,FeatureVisitor visitor,void* context,AttributeIndex* index=nullptr);
// For immutable features already validated by visit(). Keep the checked
// geometry() entry point for callers supplying independent byte spans.
bool draw_validated(const Feature& feature,GeometryVisitor visitor,void* context);
}}
