#ifndef TWATCH_SDK_API_H
#define TWATCH_SDK_API_H
#include <twatch/services.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Candidate function-table shape for both Lua bindings and C++ wrappers.
 * Not implemented/exported in firmware yet, and not a frozen Xtensa ABI.
 * Every call binds to an active owner. Arguments are copied before return;
 * pointers must refer to readable/writable caller-owned objects of the
 * declared size. No host object pointer or user callback crosses the ABI.
 * Calls execute on the managed dispatch context, never ISR/UI callback.
 * Async results arrive as runtime-delivered tw_event values, not by polling.
 */
typedef struct {
    tw_sdk_header header;
    tw_status (*identity)(tw_owner, tw_identity*);
    tw_status (*ui_create)(tw_owner, const tw_widget_spec*, tw_handle*);
    tw_status (*ui_set_text)(tw_owner, tw_handle, const tw_text*);
    tw_status (*ui_set_value)(tw_owner, tw_handle, int32_t);
    tw_status (*ui_destroy)(tw_owner, tw_handle);
    tw_status (*navigate_show)(tw_owner, tw_handle);
    tw_status (*navigate_back)(tw_owner);
    tw_status (*subscribe)(tw_owner, tw_event_kind, uint8_t enabled);
    tw_status (*timer_start)(tw_owner, const tw_timer_spec*, tw_handle*);
    tw_status (*timer_cancel)(tw_owner, tw_handle);
    tw_status (*request_submit)(tw_owner, const tw_request_spec*, tw_handle*);
    tw_status (*request_cancel)(tw_owner, tw_handle);
    tw_status (*request_result)(tw_owner, tw_handle, tw_request_result*);
    /* max_age is milliseconds; monotonic now is chosen by host. */
    tw_status (*power_read)(tw_owner, uint32_t max_age, tw_power_snapshot*);
    tw_status (*time_read)(tw_owner, uint32_t max_age, tw_time_snapshot*);
    tw_status (*gps_read)(tw_owner, uint32_t max_age, tw_gps_snapshot*);
    tw_status (*sensor_read)(tw_owner, uint32_t max_age, tw_sensor_snapshot*);
    tw_status (*diagnostics_read)(tw_owner, uint32_t max_age, tw_diagnostics_snapshot*);
    /* SDK 1.1: detach the foreground scene, retain approved background work.
     * Irreversible for this session; explicit stop/lock/shutdown retires it. */
    tw_status (*background_detach)(tw_owner);
    tw_status (*session_stop)(tw_owner); /* cooperative stop after return */
    /* SDK 1.2: owner-scoped PSRAM storage, 32 KiB/session, 16 KiB/buffer.
     * Zero-initialized; freed automatically after session quiescence.
     * No raw host pointers cross the ABI; read/write at most TW_PAYLOAD_MAX. */
    tw_status (*memory_alloc)(tw_owner, uint32_t bytes, tw_handle*);
    tw_status (*memory_read)(tw_owner, tw_handle, uint32_t offset, uint16_t count, tw_payload*);
    tw_status (*memory_write)(tw_owner, tw_handle, uint32_t offset, const tw_payload*);
    tw_status (*memory_free)(tw_owner, tw_handle);
    /* SDK 1.3: opt-in authenticated payloads, caller-owned 16-byte key.
     * Requires private storage permission, output is a portable TENC container.
     * Input and output must be distinct. Maximum plaintext 968 bytes. */
    tw_status (*encrypt_payload)(tw_owner, const uint8_t key[16], const tw_payload*, tw_payload*);
    tw_status (*decrypt_payload)(tw_owner, const uint8_t key[16], const tw_payload*, tw_payload*);
    /* SDK 1.4: HTTPS request with optional bounded custom headers. Vault
     * references are resolved by the host only for the approved identity/origin. */
    tw_status (*request_submit_headers)(tw_owner, const tw_request_spec*, const tw_http_headers*, tw_handle*);
    /* SDK 1.5: status is queue admission, not display completion. */
    tw_status (*maps_open)(tw_owner,const tw_map_launch*);
    tw_status (*maps_measure)(tw_owner,const tw_map_point*,const tw_map_point*,tw_map_measurement*);
    tw_status (*maps_query_start)(tw_owner,const tw_map_query*,uint32_t*);
    tw_status (*maps_query_poll)(tw_owner,uint32_t,tw_payload*);
    tw_status (*maps_query_cancel)(tw_owner,uint32_t);
} tw_sdk_api;

/* Use with tw_sdk_check_header on the trusted readable table extent before
 * accessing an optional function member, then also test member non-NULL. */
#define TW_SDK_MEMBER_BYTES(member) ((uint32_t)(offsetof(tw_sdk_api, member) + sizeof(((tw_sdk_api*)0)->member)))

#ifdef __cplusplus
}
#endif
#endif
