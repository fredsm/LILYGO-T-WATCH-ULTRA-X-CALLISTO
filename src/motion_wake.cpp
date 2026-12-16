#include "motion_wake.h"
#include <LilyGoLib.h>
#ifndef TWATCH_SIMULATOR
#include <initializer_list>
#include <bosch/BoschSensorDataHelper.hpp>
#include <bosch/bhy2.h>
#include "i2c_bus_manager.h"
#endif

namespace {
// One ISR writer on GPIO8. No I2C, allocation or LVGL in the edge hook.
volatile uint32_t edge_count=0, edge_tick=0;
}
#ifndef TWATCH_SIMULATOR
extern "C" void IRAM_ATTR twatch_motion_edge(){
    edge_tick=xTaskGetTickCountFromISR();
    ++edge_count;
}
#endif

namespace {
enum class Probe : uint8_t { Off, Baseline, Listening, Restore };
Probe probe=Probe::Off;
uint32_t probe_at=0, probe_edges=0, probe_events=0, arm_edges=0;
unsigned first_candidate=0, candidate=0;
float start_x=0,start_y=0,start_z=0;
bool test_event=false;
constexpr uint32_t listen_ms=8000;
MotionDetector detector;
MotionStats stats;
bool enabled=true, idle=false, armed=false, detected=false;
unsigned rate=0;
uint32_t checked_at=0;
unsigned unmatched=0;
bool verify_after_event=false;
bool backoff=false, stream_retry=false;
uint32_t failed_at=0, stream_failed_at=0;
constexpr uint32_t retry_ms=60000, stream_retry_ms=5000;

void record_event(){
    if(armed && enabled){
        detected=true;++stats.events;
        // A concurrent accelerometer stream can also assert GPIO8.
        if(!rate && probe==Probe::Off && edge_count!=arm_edges)stats.verified=true;
        unmatched=0;verify_after_event=true;
    }
}

#ifndef TWATCH_SIMULATOR
SensorXYZ raw(SensorBHI260AP::ACCEL_PASSTHROUGH,instance.sensor);
SensorXYZ corrected(SensorBHI260AP::ACCEL_CORRECTED,instance.sensor);
SensorXYZ* accel=nullptr;
using SensorId=SensorBHI260AP::BoschSensorID;
SensorId selected=SensorBHI260AP::ANY_MOTION_LOW_POWER_WAKE_UP;
bool registered=false;

void motion_event(uint8_t,uint8_t*,uint32_t,uint64_t*,void*){
    // SensorLib dispatches FIFO callbacks from the UI task, not the GPIO ISR.
    record_event();
}
bool irq_high(){return digitalRead(SENSOR_INT)==HIGH;}
void drain_fifo(){instance.sensor.update();}
bool host_interrupt_ready(){
    // Use checked reads. SensorLib's convenience getter hides read failures.
    auto* device=instance.sensor.getHandler();
    uint8_t control=0;
    if(!device || bhy2_get_host_interrupt_ctrl(&control,device)!=BHY2_OK)return false;
    if(control & (BHY2_ICTL_ACTIVE_LOW | BHY2_ICTL_EDGE |
                  BHY2_ICTL_DISABLE_FIFO_W | BHY2_ICTL_DISABLE_FIFO_NW))return false;
    return true;
}
bool arm_event(){
    if(!host_interrupt_ready())return false;
    if(registered && candidate!=first_candidate){
        if(!instance.sensor.removeResultEvent(selected,motion_event))return false;
        registered=false;
    }
    if(registered){
        if(instance.sensor.configure(selected,1,0))return true;
        instance.sensor.removeResultEvent(selected,motion_event);
        registered=false;
        return false;
    }
    const SensorId candidates[]={SensorBHI260AP::ANY_MOTION_LOW_POWER_WAKE_UP,
        SensorBHI260AP::WRIST_TILT_GESTURE, SensorBHI260AP::TILT_DETECTOR,
        SensorBHI260AP::MOTION_DETECT};
    for(unsigned i=first_candidate;i<sizeof(candidates)/sizeof(candidates[0]);++i){
        const auto id=candidates[i];
        if(!instance.sensor.onResultEvent(id,motion_event))continue;
        if(instance.sensor.configure(id,1,0)){
            first_candidate=candidate=i;
            selected=id;
            registered=true;
            return true;
        }
        instance.sensor.removeResultEvent(id,motion_event);
    }
    return false;
}
bool bus_ready(){return i2c_bus_ready(BHI260AP_SLAVE_ADDRESS_L);}
bool disarm_event(){return instance.sensor.configure(selected,0,0);}
bool configuration_active(){
    auto* device=instance.sensor.getHandler();
    bhy2_virt_sensor_conf config{};
    return device && bhy2_get_virt_sensor_cfg(selected,&config,device)==BHY2_OK &&
           config.sample_rate>0;
}
bool configure_stream(unsigned hz){
    if(accel)return accel->configure(hz,0);
    if(!hz)return true;
    for(auto* source:{&raw,&corrected}){
        if(source->enable(hz,0)){accel=source;return true;}
        source->disable();
    }
    return false;
}
#else
bool available=true, line_high=false, queued_motion=false;
bool irq_high(){return line_high;}
void drain_fifo(){
    line_high=false;
    if(queued_motion)record_event();
    queued_motion=false;
}
bool bus_ready(){return true;}
bool configured=true;
bool host_interrupt_ready(){return true;}
bool configuration_active(){return configured;}
bool simulated_sample=false;
float sim_x=0,sim_y=0,sim_z=0;
bool arm_event(){
    constexpr unsigned ids[]={143,67,48,77};
    configured=available && first_candidate<4;
    if(configured){candidate=first_candidate;stats.sensor_id=ids[candidate];}
    return configured;
}
bool disarm_event(){return true;}
bool configure_stream(unsigned){return true;}
#endif

bool stream(unsigned hz,uint32_t now){
    if(!armed && rate==hz && !stream_retry)return true;
    if(stream_retry && uint32_t(now-stream_failed_at)<stream_retry_ms)return false;
    if(!bus_ready())return false;
    // Keep the accelerometer callback registered across rate changes.
    if(armed){
        if(!disarm_event()){
            stream_retry=true;stream_failed_at=now;
            return false;
        }
        stats.armed_edges=edge_count-arm_edges;
        armed=false;
    }
    stream_retry=!configure_stream(hz);
    if(stream_retry){
        // Some firmware images accept the normal rate only. Keep a working
        // reader while waiting to retry the low-power event.
        if(hz==5 && configure_stream(10)){rate=10;detector.reset();}
        stream_failed_at=now;
        return false;
    }
    rate=hz;
    detector.reset();
    return true;
}

bool arm(uint32_t now){
    if(stats.forced || first_candidate>=4)return false;
    if(armed && !stream_retry){
        // No timer wakeups for health checks. Do not interrupt a queued FIFO read.
        if(unmatched<3 && uint32_t(now-checked_at)<(verify_after_event?1000u:retry_ms))return true;
        if(detected || irq_high())return true;
        if(!bus_ready())return false;
        checked_at=now;
        verify_after_event=false;
        ++stats.checks;
        const bool active=host_interrupt_ready() && configuration_active();
        if(active && unmatched<3)return true;
        // A disabled source or repeated unconfirmed EXT0 wakes warrant a
        // bounded fallback. Never interpret the shared GPIO alone as motion.
        ++stats.recoveries;stats.verified=false;
        // Do not blacklist a source for a bus error or a quiet wrist.
        // Three hardware wakes with no corresponding callback are evidence.
        if(unmatched>=3 && active){
            first_candidate=candidate+1;
            ++stats.source_changes;
        }
        unmatched=0;
        backoff=true;failed_at=now;
        stream(idle?5:10,now);
        return false;
    }
    if(backoff && uint32_t(now-failed_at)<retry_ms)return false;
    if(!bus_ready())return false;
#ifndef TWATCH_SIMULATOR
    const auto faults=i2c_bus_failures();
#endif
    if(stream(0,now)){
#ifndef TWATCH_SIMULATOR
        // Drain old accelerometer samples before enabling the event source.
        instance.sensor.update();
#endif
        arm_edges=edge_count;
        armed=arm_event();
        if(armed){
            ++stats.checks;
#ifndef TWATCH_SIMULATOR
            stats.sensor_id=unsigned(selected);
#endif
            if(!configuration_active()){
                stream_retry=true;stream_failed_at=now-stream_retry_ms;
            }
        }
#ifndef TWATCH_SIMULATOR
        if(i2c_bus_failures()!=faults && armed){
            // Force a confirmed disarm before allowing sleep after a bus fault.
            stream_retry=true;stream_failed_at=now-stream_retry_ms;
        }
#endif
        if(armed && !stream_retry){
            ++stats.arms;
            checked_at=now;unmatched=0;verify_after_event=false;
            backoff=false;
            return true;
        }
    }
    ++stats.failures;
    backoff=true;failed_at=now;
    return false;
}

bool take_event(){
    const bool moved=detected;
    detected=false;
    return moved;
}
}

bool clock_screen_motion_wake_enabled(){return enabled;}
void clock_screen_set_motion_wake(bool on){
    if(on!=enabled){
        motion_test_cancel();
        stats.verified=false;
        enabled=on;
        backoff=stream_retry=detected=false;
        detector.reset();
    }
    motion_set_idle(idle,millis());
}

void motion_set_idle(bool saving,uint32_t now){
    if(probe!=Probe::Off){
        if(!saving && enabled)return;
        motion_test_cancel();
    }
    if(saving!=idle){idle=saving;backoff=false;}
    if(!enabled){stream(0,now);return;}
    if(idle && arm(now))return;
    // A failed or unsupported interrupt keeps the CPU awake. Continue
    // detecting wrist motion at 5 Hz until the next bounded arm attempt.
    stream(idle?5:10,now);
}

bool motion_sample(uint32_t now,bool blank){
    if(!enabled)return false;
    // LilyGo normally services a rising edge in instance.loop(). GPIO8 is
    // level-latched, so an edge missed during RTC handover or I2C recovery
    // may leave the line high indefinitely. Never treat the level as motion.
    static uint32_t last_drain=0;
    if((armed || (rate && (idle || probe!=Probe::Off))) && !detected && irq_high() && uint32_t(now-last_drain)>=100 && bus_ready()){
        last_drain=now;
        motion_irq_serviced();
        drain_fifo();
    }
    if(probe!=Probe::Off && blank){motion_test_cancel();return false;}
    const bool event=take_event();
    if(probe==Probe::Listening){
        stats.test_edges=edge_count-probe_edges;
        stats.test_events=stats.events-probe_events;
        if(event)test_event=true;
        if(uint32_t(now-probe_at)<listen_ms && !(test_event && stats.test_edges))return false;
        if(!stream(10,now)){
            if(uint32_t(now-probe_at)>listen_ms+2000)motion_test_cancel();
            return false;
        }
#ifndef TWATCH_SIMULATOR
        if(accel)accel->hasUpdated(); // discard any pre-test sample
#endif
        probe=Probe::Restore;probe_at=now;
        stats.test_result="Hold still. Checking pose";
        return false;
    }
    if(probe!=Probe::Off && uint32_t(now-probe_at)>3000){
        motion_test_cancel();stats.test_result="No fresh acceleration";return false;
    }
    if(!rate)return event;
#ifndef TWATCH_SIMULATOR
    if(!accel || !accel->hasUpdated())return event;
    const float x=accel->getX(),y=accel->getY(),z=accel->getZ();
#else
    if(!simulated_sample)return event;
    simulated_sample=false;
    const float x=sim_x,y=sim_y,z=sim_z;
#endif
    stats.sample_valid=true;
    stats.x=int(x*1000);stats.y=int(y*1000);stats.z=int(z*1000);
    if(probe==Probe::Baseline){
        if(uint32_t(now-probe_at)<700)return false;
        start_x=x;start_y=y;start_z=z;
        if(!arm(now)){
            motion_test_cancel();stats.test_result="Cannot arm. 5 Hz fallback";return false;
        }
        probe=Probe::Listening;probe_at=now;
        probe_edges=edge_count;probe_events=stats.events;
        stats.test_result="Rotate 90 degrees and hold";
        return false;
    }
    if(probe==Probe::Restore){
        if(uint32_t(now-probe_at)<300)return false;
        const float a=start_x*start_x+start_y*start_y+start_z*start_z;
        const float b=x*x+y*y+z*z, dot=start_x*x+start_y*y+start_z*z;
        const bool rotated=a>0 && b>0.5f*a && b<2*a && (dot<=0 || dot*dot<0.5f*a*b);
        probe=Probe::Off;
        if(test_event && stats.test_edges){
            stats.verified=true;stats.test_result="Pass. Edge and motion received";
        }else if(rotated){
            stats.verified=false;
            first_candidate=candidate+1;
            ++stats.source_changes;
            stats.test_result=stats.test_edges?"No motion event. Retest next source":"No GPIO edge. Retest next source";
        }else stats.test_result="Inconclusive. Rotate farther";
        detector.reset();return false;
    }
    const bool moved=detector.sample(x,y,z,now,blank);
    if(moved && armed && !event)++stats.backup_moves;
    return event || moved;
}

void motion_test_cancel(){
    if(probe==Probe::Off)return;
    probe=Probe::Off;
    stats.test_result="Cancelled";
    detected=false;
    stream(enabled?10:0,millis());
}
void motion_test_start(){
    if(probe!=Probe::Off)return;
    if(idle){stats.test_result="Wake with touch before testing";return;}
    if(!enabled){stats.test_result="Enable Motion Screen On first";return;}
    if(first_candidate>=4){stats.test_result="No sources left. Reset to retry";return;}
    if(stats.forced){stats.test_result="Select interrupt mode first";return;}
    probe=Probe::Baseline;probe_at=millis();
    stats.test_edges=stats.test_events=0;test_event=false;
    stats.test_result="Hold still for one second";
    backoff=false;
    stream(10,probe_at);
}
void motion_use_fallback(bool force){
    motion_test_cancel();
    if(armed && !stream(10,millis())){stats.test_result="Sensor busy. Retry";return;}
    stats.forced=force;stats.verified=false;
    first_candidate=0;backoff=false;
    stats.test_result=force?"5 Hz until restart":"Ready to test";
    motion_set_idle(idle,millis());
}
void motion_guard_blocked(bool blocked){
    if(!armed || !idle || stream_retry || probe!=Probe::Off)return;
    const unsigned target=blocked && !stats.verified?5u:0u;
    if(rate==target || !bus_ready())return;
    if(configure_stream(target)){rate=target;detector.reset();}
    else {stream_retry=true;stream_failed_at=millis();}
}
bool motion_requires_polling(){
    return stream_retry || detected || (armed && irq_high()) || (enabled && idle && !armed);
}

bool motion_prepare_sleep(){
    if(!enabled)return true;
    if(probe!=Probe::Off || detected || !bus_ready())return false;
    if(armed && rate){
        motion_guard_blocked(false);
        if(rate || stream_retry)return false;
        drain_fifo();
        if(detected || irq_high())return false;
    }
    if(arm(millis())){
        if(!irq_high() && !detected)return true;
        // Manual sleep may have just borrowed the sensor. Service a pending
        // event before restoring its normal profile on this early exit.
        if(!idle){
            if(irq_high() && bus_ready())drain_fifo();
            motion_cancel_sleep();
        }
        return false;
    }
    stream(idle?5:10,millis());
    return false;
}

void motion_cancel_sleep(){
    // A failed sleep admission must not consume a pending sensor event.
    if(enabled && !idle)stream(10,millis());
}

void motion_irq_serviced(){if(armed)++stats.irq_services;}

bool motion_finish_sleep(bool sensor_woke){
    if(!enabled)return false;
    // GPIO8 is shared. Only a matching FIFO callback counts as movement.
    if(armed && bus_ready())drain_fifo();
    const bool moved=take_event();
    if(moved){++stats.sleep_events;if(sensor_woke)stats.verified=true;}
    if(sensor_woke){
        ++stats.irq_wakes;
        if(!moved){++stats.unmatched_wakes;++unmatched;}
    }
    // Manual sleep outside Smart Power only borrowed the interrupt.
    if(!idle)stream(10,millis());
    return moved;
}

MotionStats motion_stats(){
    auto out=stats;
    out.edges=edge_count;
    out.armed_edges=armed?out.edges-arm_edges:stats.armed_edges;
    if(out.edges){
#ifdef TWATCH_SIMULATOR
        out.last_edge_age=millis()-edge_tick;
#else
        out.last_edge_age=uint32_t(xTaskGetTickCount()-edge_tick)*portTICK_PERIOD_MS;
#endif
    }
    out.testing=probe!=Probe::Off;
    out.backup=armed && rate;
    out.profile=stream_retry?"Retrying":!enabled?"Off":armed?"Interrupt":
        rate==5?"Fallback 5 Hz":rate==10?"Normal 10 Hz":"Waiting";
    return out;
}

#ifdef TWATCH_SIMULATOR
void motion_sim_sample(float x,float y,float z){sim_x=x;sim_y=y;sim_z=z;simulated_sample=true;}
void motion_sim_edge(){edge_tick=millis();++edge_count;}
void motion_sim_available(bool value){available=value;}
void motion_sim_configured(bool value){configured=value;}
void motion_sim_event(){record_event();}
void motion_sim_latched_irq(bool motion){line_high=true;queued_motion=motion;}
bool motion_sim_pending(){return detected;}
#endif
