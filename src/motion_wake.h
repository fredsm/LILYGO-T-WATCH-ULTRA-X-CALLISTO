#pragma once
#include <stdint.h>

// Compare vectors over a short window. Rotation changes the direction of
// gravity even when its magnitude stays constant. Thresholds are relative to
// the resting sample so both g and m/s^2 sensor outputs work.
class MotionDetector {
    float x_=0,y_=0,z_=0;
    uint32_t baseline_=0,blank_at_=0,last_sample_=0;
    bool seeded_=false,blank_=false;
public:
    void reset(){seeded_=false;}
    bool sample(float x,float y,float z,uint32_t now,bool blank){
        if(blank!=blank_){blank_=blank;blank_at_=now;reset();}
        if(blank && uint32_t(now-blank_at_)<700)return false;
        const float norm=x*x+y*y+z*z;
        if(!(norm>0))return false;
        // Keep the reference long enough for a gradual wrist raise. A gap in
        // sensor delivery must never compare a fresh pose to a stale one.
        if(uint32_t(now-last_sample_)>900)reset();
        last_sample_=now;
        const float base=x_*x_+y_*y_+z_*z_;
        const float dx=x-x_,dy=y-y_,dz=z-z_;
        const bool moved=seeded_ &&
            (dx*dx+dy*dy+dz*dz>0.25f*base || norm>1.5625f*base || norm<0.5625f*base);
        if(!seeded_ || moved || uint32_t(now-baseline_)>=1500){
            x_=x;y_=y;z_=z;baseline_=now;seeded_=true;
        }
        return moved;
    }
};

void clock_screen_set_motion_wake(bool enabled);
bool clock_screen_motion_wake_enabled();
struct MotionStats {
    const char* profile="Off";
    uint32_t arms=0, failures=0, events=0, sleep_events=0;
    uint32_t irq_services=0, irq_wakes=0, unmatched_wakes=0;
    uint32_t checks=0, recoveries=0;
    unsigned sensor_id=0;
    uint32_t edges=0,last_edge_age=UINT32_MAX,armed_edges=0;
    uint32_t test_edges=0,test_events=0,source_changes=0,backup_moves=0;
    int x=0,y=0,z=0; // milli-units from the accelerometer
    bool sample_valid=false,verified=false,testing=false,forced=false,backup=false;
    const char* test_result="Not tested";
};
// UI task only. Idle policy is independent of admission to CPU light sleep.
MotionStats motion_stats();
void motion_test_start();
void motion_test_cancel();
void motion_use_fallback(bool force);
void motion_guard_blocked(bool blocked);
void motion_set_idle(bool idle,uint32_t now);
bool motion_sample(uint32_t now,bool blank);
bool motion_requires_polling();
bool motion_prepare_sleep();
bool motion_finish_sleep(bool sensor_woke=false);
void motion_irq_serviced();
void motion_cancel_sleep();
#ifdef TWATCH_SIMULATOR
void motion_sim_available(bool available);
void motion_sim_sample(float x,float y,float z);
void motion_sim_edge();
void motion_sim_configured(bool configured);
void motion_sim_event();
void motion_sim_latched_irq(bool motion);
bool motion_sim_pending();
#else
void clock_motion_brighten();
#endif
