#include "motion_wake.h"
#include <LilyGoLib.h>
#ifndef TWATCH_SIMULATOR
#include <initializer_list>
#include <bosch/BoschSensorDataHelper.hpp>
#include <bosch/bhy2.h>
#include "i2c_bus_manager.h"
#endif

namespace {
MotionDetector detector;
MotionStats stats;
bool enabled=true, idle=false, armed=false, detected=false;
unsigned rate=0;
bool backoff=false, stream_retry=false;
uint32_t failed_at=0, stream_failed_at=0;
constexpr uint32_t retry_ms=60000, stream_retry_ms=5000;

void record_event(){
    if(armed && enabled){detected=true;++stats.events;}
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
bool arm_event(){
    // Check the physical interrupt path as well as virtual sensor support.
    // SensorLib's convenience getter returns defaults on read failure.
    auto* device=instance.sensor.getHandler();
    uint8_t control=0;
    if(!device || bhy2_get_host_interrupt_ctrl(&control,device)!=BHY2_OK)return false;
    if(control & (BHY2_ICTL_ACTIVE_LOW | BHY2_ICTL_EDGE |
                  BHY2_ICTL_DISABLE_FIFO_W | BHY2_ICTL_DISABLE_FIFO_NW))return false;
    if(registered){
        if(instance.sensor.configure(selected,1,0))return true;
        instance.sensor.removeResultEvent(selected,motion_event);
        registered=false;
        return false;
    }
    const SensorId candidates[]={SensorBHI260AP::ANY_MOTION_LOW_POWER_WAKE_UP,
        SensorBHI260AP::WRIST_TILT_GESTURE, SensorBHI260AP::TILT_DETECTOR,
        SensorBHI260AP::MOTION_DETECT};
    for(auto id:candidates){
        if(!instance.sensor.onResultEvent(id,motion_event))continue;
        if(instance.sensor.configure(id,1,0)){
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
bool arm_event(){return available;}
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
    if(armed && !stream_retry)return true;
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
        armed=arm_event();
#ifndef TWATCH_SIMULATOR
        if(i2c_bus_failures()!=faults && armed){
            // Force a confirmed disarm before allowing sleep after a bus fault.
            stream_retry=true;stream_failed_at=now-stream_retry_ms;
        }
#endif
        if(armed && !stream_retry){
            ++stats.arms;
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
        enabled=on;
        backoff=stream_retry=detected=false;
        detector.reset();
    }
    motion_set_idle(idle,millis());
}

void motion_set_idle(bool saving,uint32_t now){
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
    if(armed && !detected && irq_high() && uint32_t(now-last_drain)>=100 && bus_ready()){
        last_drain=now;
        drain_fifo();
    }
    if(take_event())return true;
#ifndef TWATCH_SIMULATOR
    if(!rate || !accel || !accel->hasUpdated())return false;
    return detector.sample(accel->getX(),accel->getY(),accel->getZ(),now,blank);
#else
    (void)now;(void)blank;return false;
#endif
}

bool motion_requires_polling(){
    return stream_retry || detected || (armed && irq_high()) || (enabled && idle && !armed);
}

bool motion_prepare_sleep(){
    if(!enabled)return true;
    if(detected || !bus_ready())return false;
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

bool motion_finish_sleep(){
    if(!enabled)return false;
    // GPIO8 is shared. Only a matching FIFO callback counts as movement.
    if(armed && bus_ready())drain_fifo();
    const bool moved=take_event();
    if(moved)++stats.sleep_events;
    // Manual sleep outside Smart Power only borrowed the interrupt.
    if(!idle)stream(10,millis());
    return moved;
}

MotionStats motion_stats(){
    auto out=stats;
    out.profile=stream_retry?"Retrying":!enabled?"Off":armed?"Interrupt":
        rate==5?"Fallback 5 Hz":rate==10?"Normal 10 Hz":"Waiting";
    return out;
}

#ifdef TWATCH_SIMULATOR
void motion_sim_available(bool value){available=value;}
void motion_sim_event(){record_event();}
void motion_sim_latched_irq(bool motion){line_high=true;queued_motion=motion;}
bool motion_sim_pending(){return detected;}
#endif
