#pragma once
#include "map_scope.h"
#include <cstdint>
namespace maps {
enum class SearchBuildPhase:uint8_t {Idle,Extract,Sort,Merge,Encode,Assemble,Publish,Complete,Paused,Failed};
struct SearchBuildProgress {SearchBuildPhase phase=SearchBuildPhase::Idle;uint32_t tiles=0,records=0,postings=0,processed=0,total=0;char source[scope_path_capacity]{},output[64]{},message[96]{};};
// UI task only. One explicitly requested archive; no implicit scan on boot/mount.
bool search_build_start(const char* archive);
bool search_build_resume();
bool search_build_discard();
void search_build_pause();
void search_build_tick();
bool search_build_running();
SearchBuildProgress search_build_progress();
const char* search_build_phase_name(SearchBuildPhase);
}
