#ifndef TWATCH_NATIVE_H
#define TWATCH_NATIVE_H
#include <twatch/api.h>
#ifdef __cplusplus
extern "C" {
#endif
/*
 * Experimental Phase 6 entry protocol. Not a released ESP32 ABI.
 * Native code is trusted and shares the host address space. Only synchronous
 * calls with no retained pointers, tasks, threads, globals holding SDK pointers,
 * exception propagation, constructors/finalizers or unmanaged I/O are allowed.
 * A relocation-free import policy passes the API table explicitly, not via
 * exported firmware symbols. The loader ignores main's return value.
 */
#define TW_NATIVE_EXPERIMENTAL_ABI "twatch-esp32s3-xtensa-idf44-sdk1-native2-exp"
#define TW_NATIVE_MAGIC UINT32_C(0x54574E31)
#define TW_NATIVE_START 1u
#define TW_NATIVE_EVENT 2u
#define TW_NATIVE_STOP  3u
#define TW_NATIVE_UNSET ((tw_status)INT32_MIN)
typedef struct {
    uint32_t magic;
    uint32_t byte_size;
    uint32_t operation;
    tw_owner owner;
    const tw_sdk_api* api; /* null on STOP; no SDK calls after invalidation */
    tw_event event;       /* value copy, only meaningful for EVENT */
    tw_status result;     /* module MUST set status before returning */
} tw_native_frame;
static inline int tw_native_frame_valid(const tw_native_frame* f) {
    return f && f->magic == TW_NATIVE_MAGIC && f->byte_size == sizeof(*f) &&
           f->operation >= TW_NATIVE_START && f->operation <= TW_NATIVE_STOP &&
           (f->operation == TW_NATIVE_STOP ?
               f->api == NULL :
               f->api && tw_sdk_check_header(&f->api->header, f->api->header.byte_size,
                   TW_SDK_MAJOR, TW_SDK_MINOR, sizeof(tw_sdk_api)) == TW_OK);
}
#ifdef __cplusplus
}
#endif
#endif
