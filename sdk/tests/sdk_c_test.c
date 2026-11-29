#ifdef NDEBUG
#undef NDEBUG
#endif
#include <twatch/api.h>
#include <assert.h>
#include <stddef.h>
#include <stdio.h>

_Static_assert(sizeof(tw_sdk_header) == 8, "header size");
_Static_assert(offsetof(tw_sdk_header, major) == 4, "major offset");
_Static_assert(offsetof(tw_sdk_header, minor) == 6, "minor offset");
_Static_assert(sizeof(tw_owner) == 8, "owner size");
_Static_assert(sizeof(tw_handle) == 8, "handle size");
_Static_assert(sizeof(tw_status) == 4, "status width");

int main(void) {
    tw_sdk_header h = {sizeof(h), 1, 2};
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 0, sizeof(h)) == TW_OK);
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 2, sizeof(h)) == TW_OK);
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 3, sizeof(h)) == TW_INCOMPATIBLE);
    assert(tw_sdk_check_header(&h, sizeof(h), 2, 0, sizeof(h)) == TW_INCOMPATIBLE);
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 0, sizeof(h)+4) == TW_INCOMPATIBLE);
    assert(tw_sdk_check_header(NULL, sizeof(h), 1, 0, sizeof(h)) == TW_INVALID);
    assert(tw_sdk_check_header(&h, sizeof(h)-1, 1, 0, sizeof(h)) == TW_INVALID);
    h.byte_size = 3;
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 0, sizeof(h)) == TW_INVALID);
    h.byte_size = 100;
    assert(tw_sdk_check_header(&h, sizeof(h), 1, 0, sizeof(h)) == TW_INVALID);
    tw_sdk_api api = {0};
    api.header.byte_size = sizeof(api);
    api.header.major = TW_SDK_MAJOR;
    api.header.minor = TW_SDK_MINOR;
    assert(tw_sdk_check_header(&api.header, sizeof(api), TW_SDK_MAJOR, TW_SDK_MINOR,
        TW_SDK_MEMBER_BYTES(diagnostics_read)) == TW_OK);
    assert(api.diagnostics_read == NULL);
    api.header.byte_size = TW_SDK_MEMBER_BYTES(ui_create);
    assert(tw_sdk_check_header(&api.header, sizeof(api), TW_SDK_MAJOR, TW_SDK_MINOR,
        TW_SDK_MEMBER_BYTES(request_submit)) == TW_INCOMPATIBLE);
    puts("SDK C header/version negotiation: PASS");
    return 0;
}
