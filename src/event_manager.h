#pragma once
#include <stdint.h>
#include <time.h>
#include "weather.h"

// Value-only messages: no LVGL objects, borrowed buffers, or callbacks.
enum class UiEventKind : uint8_t { Clock, Battery, GPS, Timezone, Weather, Count };
struct UiEvent {
    UiEventKind kind = UiEventKind::Clock;
    uint32_t generation = 0;
    struct tm utc = {};
    int value = 0;
    bool first = false, second = false;
    // Weather worker result (value-only; status is a module enum).
    struct { WeatherSample sample{}; int status=0;
             uint32_t saved_at=0, saved_epoch=0; bool done=false; } weather;

};
struct EventStats { uint32_t published=0, consumed=0, replaced=0; unsigned pending=0; uint32_t back_coalesced=0; };
void event_manager_init();
// Thread-safe task-context mailbox, one latest value per event kind. O(1),
// no allocation and never waits for a consumer. Not an ISR API.
bool event_publish(const UiEvent& event);
bool event_take(UiEventKind kind, UiEvent& event);
EventStats event_stats();
// UI task only. A signal is a hint. The mailbox and Back latch own the data.
bool event_service_pending();
#ifndef TWATCH_SIMULATOR
void event_idle_notify(); // task context only
bool event_idle_wait(uint32_t ms);
#endif
bool ui_task_is_owner();
// Arduino setup/loop already execute on Core 1. Retain that single owner.
void ui_task_claim();

// Back button is a latched edge (mechanical bounce is intentionally merged).
// Separate from latest-value data so telemetry cannot overwrite input.
void event_back_from_isr();
bool event_take_back();
