#pragma once
#include <stdint.h>
#include <string>
#include <vector>

enum class SdAction:uint8_t { List, CreateFile, CreateFolder, Rename, Delete, Initialize, Format, Check, Benchmark };
struct SdEntry {std::string name;uint64_t size=0;bool directory=false;uint32_t modified=0;};
struct SdView {
    std::vector<SdEntry> entries;
    std::string message;
    uint64_t total=0,used=0;
    bool more=false,success=false;
};
// UI owner: one pending job at a time. No filesystem calls on the UI task.
bool sd_manager_start(SdAction action,const std::string& path="/",const std::string& name="",unsigned page=0,uint32_t expected_generation=UINT32_MAX);
bool sd_manager_busy();
bool sd_manager_poll();
const SdView& sd_manager_view();
constexpr unsigned SD_MANAGER_PAGE_SIZE=40;
