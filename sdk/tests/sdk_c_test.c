#ifdef NDEBUG
#undef NDEBUG
#endif
#include <twatch/sdk.h>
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
    puts("SDK C header/version negotiation: PASS");
    return 0;
}
