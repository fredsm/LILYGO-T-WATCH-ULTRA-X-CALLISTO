#pragma once
#include "runtime.h"
#include <twatch/api.h>

namespace twatch::sdk {
// Isolated candidate C ABI adapter. Exactly one dispatcher instance may
// be bound; a trusted manager enters an owner context for each callback.
// This is not a cross-core synchronization primitive or an ELF export.
class ApiDispatch {
public:
    using Clock = uint64_t (*)();
    ApiDispatch(Runtime& runtime, Clock clock) : runtime_(runtime), clock_(clock) {}
    ~ApiDispatch() { unbind(); }
    ApiDispatch(const ApiDispatch&) = delete;
    ApiDispatch& operator=(const ApiDispatch&) = delete;
    tw_status bind();
    void unbind();
    tw_status enter(tw_owner);
    void leave();
    const tw_sdk_api* table() const;
private:
    Runtime& runtime_;
    Clock clock_;
    tw_owner current_{};
    static ApiDispatch* bound_;
    static const tw_sdk_api api_;
    static tw_status context(tw_owner, ApiDispatch*&);
};
} // namespace twatch::sdk
