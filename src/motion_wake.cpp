#ifndef TWATCH_SIMULATOR
#include "motion_wake.h"
#include <LilyGoLib.h>
#include <initializer_list>
#include <bosch/BoschSensorDataHelper.hpp>
#include "i2c_bus_manager.h"

namespace {
SensorXYZ raw(SensorBHI260AP::ACCEL_PASSTHROUGH,instance.sensor);
SensorXYZ corrected(SensorBHI260AP::ACCEL_CORRECTED,instance.sensor);
SensorXYZ* accel=&raw;
MotionDetector detector;
bool enabled=true,streaming=false,armed=false,detected=false;
using SensorId=SensorBHI260AP::BoschSensorID;
SensorId selected=SensorBHI260AP::ANY_MOTION_LOW_POWER_WAKE_UP;
bool registered=false,unavailable=false;

void motion_event(uint8_t,uint8_t*,uint32_t,uint64_t*,void*){
    // SensorLib dispatches FIFO callbacks from the UI task, not the GPIO ISR.
    if(armed)detected=true;
}
bool arm_event(){
    if(registered)return instance.sensor.configure(selected,1,0);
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
}

bool clock_screen_motion_wake_enabled(){return enabled;}
void clock_screen_set_motion_wake(bool on){
    enabled=on;
    unavailable=false;
    detector.reset();
    if(on && !streaming){
        for(auto* source:{&raw,&corrected}){
            if(source->enable(10,0)){
                accel=source;
                streaming=true;
                break;
            }
            source->disable();
        }
    }else if(!on && streaming){
        accel->disable();
        streaming=false;
    }
}

bool motion_sample(uint32_t now,bool blank){
    if(!enabled)return false;
    if(!streaming){
        static uint32_t retry=0;
        if(uint32_t(now-retry)>=5000 && i2c_bus_ready(BHI260AP_SLAVE_ADDRESS_L)){
            retry=now;
            clock_screen_set_motion_wake(true);
        }
        return false;
    }
    if(!accel->hasUpdated())return false;
    return detector.sample(accel->getX(),accel->getY(),accel->getZ(),now,blank);
}

bool motion_requires_polling(){
    return enabled && (unavailable || !streaming);
}

bool motion_prepare_sleep(){
    if(!enabled)return true;
    if(motion_requires_polling() || !i2c_bus_ready(BHI260AP_SLAVE_ADDRESS_L))return false;
    const auto faults=i2c_bus_failures();
    // Stop periodic data before arming GPIO8. Otherwise every 10 Hz sample
    // could wake the processor. Keep the acceleration callback registered.
    if(!accel->configure(0,0)){
        streaming=accel->configure(10,0);
        if(!streaming)accel->disable();
        return false;
    }
    instance.sensor.update();
    detected=false;
    armed=arm_event();
    if(armed && i2c_bus_failures()==faults)return true;
    // Unsupported BHI images stay in polling mode until the next toggle.
    unavailable=!registered && i2c_bus_failures()==faults;
    motion_finish_sleep();
    return false;
}

bool motion_finish_sleep(){
    if(!enabled)return false;
    if(armed){
        // Other BHI events share this line. Only a motion FIFO event may
        // turn on the display, even when the GPIO woke the processor.
        instance.sensor.update();
        armed=false;
        instance.sensor.configure(selected,0,0);
    }
    detector.reset();
    streaming=accel->configure(10,0);
    if(!streaming)accel->disable();
    return detected;
}
#endif
