#ifndef TWATCH_SDK_SERVICES_H
#define TWATCH_SDK_SERVICES_H
#include <twatch/events.h>
#include <string.h>

#define TW_PATH_MAX 128u
#define TW_URL_MAX 512u
#define TW_PAYLOAD_MAX 1024u

typedef struct {
    uint16_t length;
    uint8_t bytes[TW_PAYLOAD_MAX];
} tw_payload;

typedef uint32_t tw_request_kind;
#define TW_STORAGE_READ    1u
#define TW_STORAGE_REPLACE 2u
#define TW_STORAGE_REMOVE  3u
#define TW_NETWORK_HTTPS   4u

typedef uint32_t tw_http_method;
#define TW_HTTP_GET    1u
#define TW_HTTP_POST   2u
#define TW_HTTP_PUT    3u
#define TW_HTTP_PATCH  4u
#define TW_HTTP_DELETE 5u

#define TW_REQUEST_BACKGROUND UINT32_C(1)

/* target is a canonical relative private path (storage), or HTTPS URL.
 * The host derives the storage root and checks endpoint policy. No credentials or headers in this legacy structure; no raw sockets, filesystem
 * mounts or transport pointers. Use the separate SDK 1.4 header block. */
typedef struct {
    tw_request_kind kind;
    uint32_t flags;
    tw_http_method method;
    uint32_t offset;
    uint16_t read_limit;
    uint16_t target_length;
    char target[TW_URL_MAX + 1u];
    tw_payload body;
} tw_request_spec;

/* SDK 1.4: separate, bounded header block; the original request ABI is unchanged.
 * Each entry is source byte, NUL-terminated name, NUL-terminated value/reference.
 * Use the helper below; the host independently validates the entire block. */
#define TW_HTTP_HEADER_BYTES 1024u
#define TW_HTTP_HEADER_COUNT 6u
#define TW_HTTP_HEADER_LITERAL 1u
#define TW_HTTP_HEADER_VAULT 2u
typedef struct {
    uint16_t length;
    uint8_t bytes[TW_HTTP_HEADER_BYTES];
} tw_http_headers;
static inline tw_status tw_http_header_add(tw_http_headers* headers,uint8_t source,
                                           const char* name,const char* value) {
    if(!headers||!name||!value||(source!=TW_HTTP_HEADER_LITERAL&&source!=TW_HTTP_HEADER_VAULT)||
       headers->length>TW_HTTP_HEADER_BYTES)return TW_INVALID;
    size_t n=strlen(name),v=strlen(value);
    if(!n||n>63||v>512)return TW_INVALID;
    if(n+v+3>TW_HTTP_HEADER_BYTES-headers->length)return TW_LIMIT;
    uint8_t* p=headers->bytes+headers->length;
    *p++=source;memcpy(p,name,n+1);memcpy(p+n+1,value,v+1);
    headers->length+=(uint16_t)(n+v+3);return TW_OK;
}

typedef struct {
    tw_status status;
    int32_t detail; /* HTTP status on successful transport; otherwise backend status */
    tw_payload body;
} tw_request_result;

/* SDK 1.5: E7 coordinates; no host pointers or raw UI handles. */
#define TW_MAP_OPEN 0u
#define TW_MAP_SHOW_LOCATION 1u
#define TW_MAP_NAVIGATE 2u
#define TW_MAP_NAVIGATE_OFFLINE 3u
typedef struct {
    int32_t latitude_e7,longitude_e7;
    uint8_t action,profile;
    uint8_t avoid_highways,prefer_trails;
} tw_map_launch;
typedef struct {int32_t latitude_e7,longitude_e7;} tw_map_point;
typedef struct {double distance_m,bearing_deg;} tw_map_measurement;
/* Foreground query: one result page, bounded by TW_PAYLOAD_MAX.
 * kind: 0 map search, 1 personal search, 2 saved place ID, 3 sources, 4 coverage.
 * Query result is UTF-8 JSON; poll consumes completed result. */
typedef struct {
    uint8_t kind,zoom;
    uint16_t reserved;
    uint32_t saved_id;
    tw_map_point point;
    char query[128];
} tw_map_query;
/* All snapshots have host monotonic sample timestamps. Unavailable/freshness
 * is a status, not a fabricated reading. Reads don't start hardware. */
typedef struct {
    uint64_t sample_ms;
    int32_t battery_percent;  /* -1 if battery unknown */
    uint32_t cpu_mhz;
    uint8_t charging;
    uint8_t screen_off;
    uint8_t locked;
    uint8_t sleeping;
} tw_power_snapshot;

typedef struct {
    uint64_t sample_ms;
    int64_t utc_seconds;
} tw_time_snapshot;

typedef struct {
    uint64_t sample_ms;
    int32_t latitude_e7;
    int32_t longitude_e7;
    uint8_t valid_fix;
} tw_gps_snapshot;

typedef struct {
    uint64_t sample_ms;
    int32_t acceleration_mg[3];
    uint32_t valid_mask; /* bit 0: accelerometer */
} tw_sensor_snapshot;

typedef struct {
    uint64_t sample_ms;
    uint32_t internal_free;
    uint32_t internal_min;
    uint32_t internal_largest;
    uint32_t psram_free;
    uint32_t ui_max_gap_ms;
    uint32_t ui_stalls;
    int32_t core_load[2]; /* -1 invalid */
} tw_diagnostics_snapshot;
#endif
