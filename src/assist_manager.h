#pragma once
#include <stdint.h>

// Main/UI task API: one outstanding voice request; no LVGL dependencies.
// A nonzero token is unique to this request. Other callers cannot finish,
// cancel or read a request without its token. Results remain until next start.
enum class AssistState : uint8_t { Idle, Recording, Saving, Uploading, Cancelling, Complete, Failed, Cancelled };
struct AssistResult {
    AssistState state=AssistState::Idle;
    uint32_t elapsed_ms=0;
    int level=0;
    char transcript[256]{};
    char response[600]{};
    char status[96]{};
};
uint32_t assist_start();
const char* assist_start_error(); // main task, last admission failure
bool assist_finish(uint32_t token);
bool assist_cancel(uint32_t token);
void assist_cancel_all();
bool assist_result(uint32_t token,AssistResult& out);
bool assist_busy();
void assist_manager_tick(); // main loop, independent of current screen
