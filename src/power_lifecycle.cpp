#include "power_lifecycle.h"
#include <stdio.h>
void PowerLifecycle::sample_battery(uint32_t at,int percent,bool charging){
    auto& n=stats_.history_count;
    auto& history=stats_.history;
    if(percent<0 || percent>100 || (n && uint32_t(at-history[n-1].at)<900000))return;
    if(n==8){
        for(unsigned i=1;i<n;++i)history[i-1]=history[i];
        --n;
    }
    history[n].at=at;history[n].percent=percent;history[n].charging=charging;
    ++n;
}
void power_blocks(char* out,unsigned size,uint32_t mask,const uint64_t* durations){
    static const char* const names[]={"Radio","Audio","SD","Display","SPI","I2C","Peripheral",
        "Deadline","USB","Motion","IRQ","Driver","Add-on","Panel","USB power","Radio job"};
    if(!size)return;
    unsigned used=0;out[0]=0;
    for(unsigned i=0;i<16;++i){
        if(!(mask&(1u<<i)) || (durations && !durations[i]))continue;
        int n=durations?snprintf(out+used,size-used,"%s%s %lus",used?", ":"",names[i],
                                  (unsigned long)(durations[i]/1000)):
                        snprintf(out+used,size-used,"%s%s",used?", ":"",names[i]);
        if(n<0 || unsigned(n)>=size-used)return;
        used+=unsigned(n);
    }
    if(!used)snprintf(out,size,"None");
}
void PowerLifecycle::observe(uint32_t blocks,uint32_t now){
    for(unsigned i=0;i<16;++i)
        if(observed_&(1u<<i))stats_.blocked_ms[i]+=uint32_t(now-observed_at_);
    observed_=blocks;observed_at_=now;
    if(!(blocks&BlockPanel))stats_.prior_blocks=blocks;
}
void PowerLifecycle::saving(bool active,uint32_t now){
    if(shutting_)return;
    if(stats_.mode==PowerMode::Saving)stats_.saving_ms+=uint32_t(now-saving_at_);
    stats_.mode=active?PowerMode::Saving:PowerMode::Awake;
    saving_at_=now;
}
void PowerLifecycle::screen(bool off,uint32_t now,bool glance){
    if(shutting_ || stats_.stage==PowerStage::LightSleep)return;
    stats_.motion_glance=glance && !off;
    if(stats_.motion_glance){
        // The panel needs the CPU for rendering, but service policies and
        // idle accounting continue unchanged until intentional input.
        stats_.stage=PowerStage::Awake;
        ++stats_.motion_glances;
        return;
    }
    if(!off)saving(false,now);
    if(!off && observed_){observe(observed_,now);observed_=0;}
    stats_.stage=off?PowerStage::ScreenOff:PowerStage::Awake;
    stats_.blockers=0;
    if(off)off_at_=now;
}
bool PowerLifecycle::idle_due(uint32_t now) const{
    return stats_.stage==PowerStage::ScreenOff && uint32_t(now-off_at_)>=idle_grace_ms;
}
void PowerLifecycle::begin_shutdown(uint32_t now){
    if(shutting_)return;
    saving(false,now);
    observe(0,now);
    stats_.motion_glance=false;
    shutting_=true;shutdown_at_=now;stats_.stage=PowerStage::Stopping;stats_.blockers=0;
}
void PowerLifecycle::cancel_shutdown(){
    if(!shutting_ || stats_.stage==PowerStage::DeepSleep)return;
    shutting_=false;stats_.stage=PowerStage::Awake;
    stats_.blockers=stats_.shutdown_blockers=stats_.shutdown_ms=0;
}
bool PowerLifecycle::advance(uint32_t blockers,uint32_t now){
    if(!shutting_ || stats_.stage==PowerStage::DeepSleep)return false;
    stats_.blockers=blockers;stats_.shutdown_blockers|=blockers;
    const auto elapsed=uint32_t(now-shutdown_at_);
    if(elapsed>stats_.max_drain_ms)stats_.max_drain_ms=elapsed;
    if(blockers)return false;
    switch(stats_.stage){
        case PowerStage::Stopping:stats_.stage=PowerStage::FinalStorage;break;
        case PowerStage::FinalStorage:stats_.stage=PowerStage::Draining;break;
        case PowerStage::Draining:stats_.stage=PowerStage::Drivers;break;
        case PowerStage::Drivers:stats_.mode=PowerMode::DeepSleep;stats_.stage=PowerStage::DeepSleep;stats_.shutdown_ms=elapsed;break;
        default:return false;
    }
    return true;
}
void PowerLifecycle::light_enter(uint32_t now){
    if(shutting_)return;
    observe(0,now);
    stats_.stage=PowerStage::LightSleep;stats_.blockers=0;stats_.last_idle_blockers=0;light_at_=now;++stats_.light_entries;
}
void PowerLifecycle::light_exit(uint32_t now,bool slept,WakeReason reason){
    if(stats_.stage!=PowerStage::LightSleep)return;
    stats_.last_light_ms=uint32_t(now-light_at_);
    stats_.last_wake=slept?reason:WakeReason::Failed;
    if(slept){++stats_.light_wakes;stats_.light_ms+=stats_.last_light_ms;}
    else ++stats_.light_aborts;
    stats_.stage=PowerStage::ScreenOff;off_at_=now;stats_.blockers=0;
}
void PowerLifecycle::reboot(){observed_=observed_at_=0;stats_=PowerLifecycleStats{};shutting_=false;off_at_=shutdown_at_=light_at_=0;}
PowerLifecycleStats PowerLifecycle::snapshot(uint32_t now) const{
    auto s=stats_;
    if(s.mode==PowerMode::Saving)s.saving_ms+=uint32_t(now-saving_at_);
    for(unsigned i=0;i<16;++i)
        if(observed_&(1u<<i))s.blocked_ms[i]+=uint32_t(now-observed_at_);
    s.shutdown_ms=shutdown_duration(now);
    return s;
}
const char* power_stage_name(PowerStage stage){
    switch(stage){
        case PowerStage::ScreenOff:return "Screen off";
        case PowerStage::LightSleep:return "CPU asleep";
        case PowerStage::Stopping:return "Stopping workers";
        case PowerStage::FinalStorage:return "Final storage";
        case PowerStage::Draining:return "Draining";
        case PowerStage::Drivers:return "Driver shutdown";
        case PowerStage::DeepSleep:return "Deep sleep";
        default:return "Awake";
    }
}
