#include "../../src/mouse_startup_state.h"
#include "../../src/ble_power.h"
#include "../../src/boot_recovery.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    using Adv=BleAdvertising;
    Adv adv;
    CHECK(adv.step(0,false,Adv::Started)==Adv::None);
    CHECK(adv.step(1,true,Adv::NoEvent)==Adv::Stop);
    CHECK(adv.step(2,true,Adv::NoEvent)==Adv::None);
    CHECK(adv.step(2,true,Adv::Started)==Adv::None && adv.pending==Adv::Stop);
    CHECK(adv.step(3,true,Adv::Stopped)==Adv::Slow);
    CHECK(adv.step(4,true,Adv::Started)==Adv::None && adv.slow && adv.reductions==1);
    Adv retry=adv;
    CHECK(retry.step(5,false,Adv::NoEvent)==Adv::Stop);
    CHECK(retry.step(6,false,Adv::Error)==Adv::None && retry.slow);
    CHECK(retry.step(1005,false,Adv::NoEvent)==Adv::None);
    CHECK(retry.step(1006,false,Adv::NoEvent)==Adv::Stop);
    CHECK(adv.step(5,false,Adv::NoEvent)==Adv::Stop);
    CHECK(adv.step(6,false,Adv::Stopped)==Adv::Fast);
    CHECK(adv.step(7,false,Adv::Started)==Adv::None && !adv.slow);
    CHECK(adv.step(8,true,Adv::NoEvent)==Adv::Stop);
    CHECK(adv.step(9,true,Adv::Linked)==Adv::None);
    CHECK(adv.step(10,true,Adv::Stopped)==Adv::None && adv.linked);
    CHECK(adv.step(11,true,Adv::Disconnected)==Adv::Fast);
    CHECK(adv.step(12,true,Adv::Started)==Adv::Stop);
    CHECK(adv.step(13,true,Adv::Stopped)==Adv::Slow);
    CHECK(adv.step(14,true,Adv::Error)==Adv::Fast && adv.failures==1);
    CHECK(adv.step(15,true,Adv::Started)==Adv::None && !adv.slow);
    CHECK(adv.step(30013,true,Adv::NoEvent)==Adv::None);
    CHECK(adv.step(30014,true,Adv::NoEvent)==Adv::Stop);
    CHECK(adv.step(30015,false,Adv::Stopped)==Adv::Fast);
    CHECK(adv.step(38015,false,Adv::NoEvent)==Adv::Abort);
    BlePowerPolicy policy;
    policy.update(1,true,false,true);
    CHECK(policy.idle && policy.entries==1);
    policy.update(2,true,true,true);
    CHECK(!policy.idle && policy.restores==1);
    policy.update(0xffffff00u,true,false,true);
    CHECK(!policy.idle && policy.remaining(0xffffff00u)==5000);
    policy.update(4743,true,false,true);
    CHECK(!policy.idle && policy.remaining(4743)==1);
    policy.update(4744,true,false,true);
    CHECK(policy.idle && policy.entries==2);
    policy.update(4745,false,false,true);
    CHECK(!policy.idle && !policy.cooling);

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
