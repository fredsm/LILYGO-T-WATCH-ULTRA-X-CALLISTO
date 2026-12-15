#include "../../src/mouse_startup_state.h"
#include "../../src/ble_power.h"
#include "../../src/ble_link_power.h"
#include "../../src/boot_recovery.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    BleLinkPolicy link;
    link.reset(0);
    CHECK(link.poll(0,false,false) && link.sent==BleInterval::Normal);
    link.finish(1,true,40,0);
    CHECK(link.stats.applied==BleInterval::Normal);
    link.activity(BleTraffic::Idle,2);
    CHECK(!link.poll(5001,true,false));
    CHECK(link.poll(5002,true,false) && link.sent==BleInterval::Saving);
    link.activity(BleTraffic::Transfer,5003);
    CHECK(!link.poll(5003,true,false));
    link.finish(5004,true,180,2);
    CHECK(link.poll(5004,true,false) && link.sent==BleInterval::Performance);
    link.finish(5005,true,40,0);
    CHECK(link.stats.applied==BleInterval::Unknown && link.stats.failures==1);
    CHECK(!link.poll(10004,true,false) && link.stats.retry_ms==1);
    CHECK(link.poll(10005,true,false));
    CHECK(!link.poll(18004,true,false));
    CHECK(!link.poll(18005,true,false) && link.stats.timeouts==1 && link.stats.retry_ms==30000);
    CHECK(link.poll(48005,true,false));
    link.finish(48006,false);
    CHECK(!link.poll(90000,true,false) && link.stats.failures==3);
    link.activity(BleTraffic::Routine,90001);
    CHECK(link.poll(90001,false,false) && link.sent==BleInterval::Normal);
    link.finish(90002,true,40,0);
    CHECK(link.poll(90003,false,true) && link.sent==BleInterval::Performance);
    link.reset(0xffffff00u);
    link.activity(BleTraffic::Idle,0xffffff00u);
    CHECK(link.poll(4744,true,false) && link.sent==BleInterval::Saving);
    link.finish(4745,true,200,2);
    CHECK(link.poll(4746,false,false) && link.sent==BleInterval::Normal);
    link.reset(4747);
    link.finish(4748,true,40,0);
    CHECK(!link.stats.pending && link.stats.applied==BleInterval::Unknown);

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
