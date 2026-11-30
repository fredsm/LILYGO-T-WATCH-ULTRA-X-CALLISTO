#pragma once

// UI is a single owner on Core 1. Only independent, cross-core-safe
// workers use this low-priority, no-affinity creation path.
namespace watch_tasks {
constexpr int ui_core = 1;
constexpr unsigned background_priority = 1;
constexpr unsigned ui_priority = 3;
static_assert(ui_priority > background_priority, "UI must preempt background work");
}

// Simulator builds use the matching FreeRTOS task mock headers, so they
// exercise the same helper contract and failure behavior as firmware.
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdint.h>

namespace watch_tasks {
inline BaseType_t start_background(TaskFunction_t task, const char* name,
                                  uint32_t stack_bytes, void* arg,
                                  TaskHandle_t* handle = nullptr) {
    // ESP-IDF's stack size is in bytes (not vanilla FreeRTOS words).
    // The scheduler chooses either core; no second worker/stack is allocated.
    return xTaskCreatePinnedToCore(task, name, stack_bytes, arg,
                                  background_priority, handle, tskNO_AFFINITY);
}

// Called by the pinned Arduino loop at the end of setup, not by a worker.
// Keep Arduino's startup priority while drivers are being initialized.
inline void prioritize_ui() { vTaskPrioritySet(nullptr, ui_priority); }
}
