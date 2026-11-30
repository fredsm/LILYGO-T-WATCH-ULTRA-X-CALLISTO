#pragma once
#include <stdint.h>

// Testable startup barrier: advertising can begin only once all services
// and the advertisement payload have actually been acknowledged by the stack.
struct MouseStartupState {
    bool services=false, payload=false;
    bool requested=false;
    static constexpr uint32_t timeout_ms=8000;
    bool request_advertising(){
        if(!services || !payload || requested)return false;
        requested=true;return true;
    }
    bool timed_out(uint32_t now,uint32_t start)const{
        return uint32_t(now-start)>=timeout_ms;
    }
};
