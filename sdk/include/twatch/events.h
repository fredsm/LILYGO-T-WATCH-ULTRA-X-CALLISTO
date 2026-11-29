#ifndef TWATCH_SDK_EVENTS_H
#define TWATCH_SDK_EVENTS_H
#include <twatch/ui.h>

typedef uint32_t tw_event_kind;
#define TW_EVENT_CLICK     1u
#define TW_EVENT_CHANGE    2u
#define TW_EVENT_SUBMIT    3u
#define TW_EVENT_BACK      4u
#define TW_EVENT_TIMER     5u
#define TW_EVENT_BATTERY   6u
#define TW_EVENT_TIME      7u
#define TW_EVENT_GPS       8u
#define TW_EVENT_NETWORK   9u
#define TW_EVENT_STORAGE   10u
#define TW_EVENT_BACKGROUND UINT32_C(1)

typedef struct {
    tw_event_kind kind;
    uint32_t flags;       /* host-generated; explicitly approved background work */
    tw_handle subject;     /* value-only widget/timer/request correlation */
    uint64_t timestamp_ms; /* host monotonic time, not wall clock */
    tw_status status;
    int32_t value;
    tw_text text;
} tw_event;

#define TW_TIMER_BACKGROUND UINT32_C(1)
typedef struct {
    uint32_t delay_ms;
    uint32_t interval_ms; /* zero for one-shot; no catch-up burst */
    uint32_t flags;
} tw_timer_spec;
#endif
