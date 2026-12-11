#ifndef TWATCH_SDK_UI_H
#define TWATCH_SDK_UI_H
#include <twatch/sdk.h>

/* Candidate 2B–2D contracts. Layout is flow-based and host-owned:
 * no raw coordinates, LVGL handles, styles, input drivers or callbacks.
 * Text limits are bytes, not Unicode code points. */
#define TW_TEXT_MAX 160u
typedef struct {
    uint16_t length;
    char bytes[TW_TEXT_MAX + 1u];
} tw_text;

typedef uint32_t tw_widget_kind;
#define TW_WIDGET_SCREEN    1u
#define TW_WIDGET_CONTAINER 2u
#define TW_WIDGET_LABEL     3u
#define TW_WIDGET_BUTTON    4u
#define TW_WIDGET_TOGGLE    5u
#define TW_WIDGET_SLIDER    6u
#define TW_WIDGET_TEXT      7u
#define TW_WIDGET_NUMBER    8u
#define TW_WIDGET_PASSWORD  9u

typedef struct {
    tw_widget_kind kind;
    tw_handle parent;       /* zero for screen; otherwise own container/screen */
    tw_text text;           /* label/caption; initial value for text/number */
    int32_t min_value;      /* sliders only */
    int32_t max_value;
    int32_t value;          /* slider or toggle */
    uint16_t input_limit;   /* text/number/password; 1..TW_TEXT_MAX */
} tw_widget_spec;

/* Host renderer receives copied commands in FIFO order. It must report
 * renderer failure and tear down the scene rather than silently diverge.
 * No app callback/function pointer is carried in any command. */
typedef uint32_t tw_ui_op;
#define TW_UI_CREATE     1u
#define TW_UI_SET_TEXT   2u
#define TW_UI_SET_VALUE  3u
#define TW_UI_DESTROY    4u
#define TW_UI_SHOW       5u
#define TW_UI_EXIT       6u
#define TW_UI_MAPS       7u

typedef struct {
    tw_owner owner;
    tw_ui_op op;
    uint32_t scene_epoch; /* SHOW/EXIT: reject events from previous scene visit */
    tw_handle subject;
    tw_widget_spec spec;
} tw_ui_command;

#endif
