#include "../../src/mouse_startup_state.h"
#include "../../src/boot_recovery.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    // Either asynchronous completion may arrive first, but neither by
    // itself is enough; duplicate completions never double-start advertising.
    MouseStartupState first;
    CHECK(!first.request_advertising());
    first.payload=true;
    CHECK(!first.request_advertising());
    first.services=true;
    CHECK(first.request_advertising());
    CHECK(!first.request_advertising());
    first.requested=false; // disconnect: advertise again
    CHECK(first.request_advertising());
    MouseStartupState second;
    second.services=true;
    CHECK(!second.request_advertising());
    second.payload=true;
    CHECK(second.request_advertising());
    CHECK(!second.timed_out(7999,0));
    CHECK(second.timed_out(8000,0));
    CHECK(second.timed_out(7984,0xfffffff0u));
    CHECK(!boot_recovery_required(BootCause::Normal));
    CHECK(boot_recovery_required(BootCause::Panic));
    CHECK(boot_recovery_required(BootCause::Watchdog));
    CHECK(boot_recovery_required(BootCause::Brownout));
    boot_recovery_begin();
    CHECK(!boot_recovery_active());
}
