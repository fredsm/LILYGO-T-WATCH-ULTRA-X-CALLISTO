#ifndef TWATCH_SDK_H
#define TWATCH_SDK_H

/* Phase 2 candidate contract. NOT a released native ABI.
 * C99/C++ compatible, no Arduino, STL, LVGL or FreeRTOS dependencies.
 * All structs passed across the future native boundary use native target
 * alignment and a compatible calling convention; do not serialize as bytes.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TW_SDK_MAJOR 1u
#define TW_SDK_MINOR 5u
#define TW_PACKAGE_ID_MAX 96u
#define TW_TOOL_ID_MAX 48u

typedef int32_t tw_status;
#define TW_OK             ((tw_status)0)
#define TW_INVALID        ((tw_status)-1)
#define TW_INCOMPATIBLE   ((tw_status)-2)
#define TW_UNAVAILABLE    ((tw_status)-3)
#define TW_DENIED         ((tw_status)-4)
#define TW_STALE          ((tw_status)-5)
#define TW_BUSY           ((tw_status)-6)
#define TW_LIMIT          ((tw_status)-7)
#define TW_CANCELLED      ((tw_status)-8)
#define TW_IO_ERROR       ((tw_status)-9)
#define TW_NOT_FOUND      ((tw_status)-10)

/* Prefix for future append-only function tables. byte_size includes prefix.
 * Major must match; host minor must be >= required minor. Callers also check
 * member presence before reading any extension of the table.
 */
typedef struct {
    uint32_t byte_size;
    uint16_t major;
    uint16_t minor;
} tw_sdk_header;

/* This check is for a trusted, readable in-process table; it does not validate
 * arbitrary pointer accessibility or a native module's machine ABI.
 */
static inline tw_status tw_sdk_check_header(const tw_sdk_header *header,
                                            size_t accessible_bytes,
                                            uint16_t required_major,
                                            uint16_t required_minor,
                                            uint32_t required_bytes) {
    if (!header || accessible_bytes < sizeof(tw_sdk_header) ||
        required_major == 0 || required_bytes < sizeof(tw_sdk_header))
        return TW_INVALID;
    if (header->byte_size < sizeof(tw_sdk_header) ||
        header->byte_size > accessible_bytes) return TW_INVALID;
    if (header->major != required_major || header->minor < required_minor ||
        header->byte_size < required_bytes) return TW_INCOMPATIBLE;
    return TW_OK;
}

/* Session-local tokens; zero slot/generation is invalid. The host checks
 * every request against its own registry, never against self-declared claims.
 * Native code is trusted; these tokens are lifetime guards, not a sandbox.
 */
typedef struct {
    uint32_t slot;
    uint32_t generation;
} tw_owner;

typedef struct {
    uint32_t slot;
    uint32_t generation;
} tw_handle;

typedef uint32_t tw_permissions;
#define TW_PERM_POWER_READ      (UINT32_C(1) << 0)
#define TW_PERM_TIME_READ       (UINT32_C(1) << 1)
#define TW_PERM_SENSORS_READ    (UINT32_C(1) << 2)
#define TW_PERM_GPS_READ        (UINT32_C(1) << 3)
#define TW_PERM_STORAGE_PRIVATE (UINT32_C(1) << 4)
#define TW_PERM_NETWORK_HTTPS   (UINT32_C(1) << 5)
#define TW_PERM_BLUETOOTH       (UINT32_C(1) << 6)
#define TW_PERM_LORA            (UINT32_C(1) << 7)
#define TW_PERM_AUDIO           (UINT32_C(1) << 8)
#define TW_PERM_NOTIFICATIONS   (UINT32_C(1) << 9)
#define TW_PERM_BACKGROUND      (UINT32_C(1) << 10)
#define TW_PERM_DIAGNOSTICS      (UINT32_C(1) << 11)
#define TW_PERM_MAPS_OPEN         (UINT32_C(1) << 12)
#define TW_PERM_MAPS_READ         (UINT32_C(1) << 13)
#define TW_PERM_MAPS_PERSONAL_READ (UINT32_C(1) << 14)
#define TW_PERM_ALL              ((UINT32_C(1) << 15) - 1u)

/* Immutable snapshot returned by the host in caller-owned storage.
 * Permission bits describe granted, not merely requested, permissions.
 */
typedef struct {
    tw_owner owner;
    tw_permissions granted;
    char package_id[TW_PACKAGE_ID_MAX + 1u];
    char tool_id[TW_TOOL_ID_MAX + 1u];
} tw_identity;

#ifdef __cplusplus
}
#endif
#endif
