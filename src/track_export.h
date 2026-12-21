#pragma once
// Worker-only, explicit native track to GPX conversion; never replaces or
// removes the source recording. The callback may cooperatively cancel.
namespace track_export {
enum class Result {Saved,Exists,Invalid,Unavailable,Cancelled};
Result gpx(const char* source,bool (*keep_going)(void*)=nullptr,void* context=nullptr);
}
