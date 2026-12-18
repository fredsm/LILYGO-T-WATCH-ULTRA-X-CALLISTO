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
        "Deadline","USB","Motion","IRQ","Driver","Add-on","Panel","USB host/attach","Radio job"};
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
    // Display input can be timestamped just before the latest service pass.
    // Avoid treating a small backstep as an entire millis() rollover.
    if(saving_at_ && uint32_t(saving_at_-now)<1000u)now=saving_at_;
    if(stats_.mode==PowerMode::Saving)stats_.saving_ms+=uint32_t(now-saving_at_);
    else if(stats_.mode==PowerMode::Awake)stats_.awake_ms+=uint32_t(now-saving_at_);
    if(active && stats_.mode!=PowerMode::Saving)++stats_.saving_entries;
    stats_.mode=active?PowerMode::Saving:PowerMode::Awake;
    saving_at_=now;
}
void PowerLifecycle::screen(bool off,uint32_t now,bool glance){
    if(shutting_ || stats_.stage==PowerStage::LightSleep)return;
    if(blank_ && !off)stats_.blank_ms+=uint32_t(now-blank_at_);
    if(!blank_ && off)blank_at_=now;
    blank_=off;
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
    if(off){off_at_=now;stats_.last_idle_blockers=0;}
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
void PowerLifecycle::light_exit(uint32_t now,bool slept,WakeReason reason,uint8_t grouped){
    if(stats_.stage!=PowerStage::LightSleep)return;
    stats_.last_light_ms=uint32_t(now-light_at_);
    stats_.last_wake=slept?reason:WakeReason::Failed;
    if(slept){
        if(stats_.last_light_ms<250 && rapid_.event(now,30000,3)){
            ++stats_.short_sleep_bursts;stats_.burst_source=reason;
        }
        if(frequent_.event(now,60000,10)){
            ++stats_.frequent_wakes;stats_.burst_source=reason;
        }
    }
    if(slept && grouped>1)++stats_.grouped_wakes;
    if(slept && reason==WakeReason::ApiSchedule)++stats_.scheduled_wakes;
    if(slept && reason==WakeReason::Motion)++stats_.motion_cpu_wakes;
    if(slept){++stats_.light_wakes;stats_.light_ms+=stats_.last_light_ms;}
    else ++stats_.light_aborts;
    stats_.stage=PowerStage::ScreenOff;off_at_=now;stats_.blockers=0;
}
void PowerLifecycle::reboot(){rapid_=frequent_=PowerBurst{};blank_=false;observed_=observed_at_=0;stats_=PowerLifecycleStats{};shutting_=false;off_at_=shutdown_at_=light_at_=0;}
PowerLifecycleStats PowerLifecycle::snapshot(uint32_t now) const{
    auto s=stats_;
    if(blank_)s.blank_ms+=uint32_t(now-blank_at_);
    const uint32_t mode_elapsed=saving_at_ && uint32_t(saving_at_-now)<1000u?0u:now-saving_at_;
    if(s.mode==PowerMode::Saving)s.saving_ms+=mode_elapsed;
    else if(s.mode==PowerMode::Awake)s.awake_ms+=mode_elapsed;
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

void power_trial_radios(char* out,unsigned size,uint8_t mask){
    snprintf(out,size,"%s%s%s%s%s",mask&1?"Wi-Fi ":"",mask&2?"BLE ":"",
             mask&4?"LoRa ":"",mask&8?"GPS ":"",mask&16?"NFC":mask?"":"None");
}
bool BatteryTrials::start(uint32_t now,int pct,bool enabled,uint32_t delay,const PowerLifecycleStats& s,uint8_t radios){
    if(running_ || pct<0 || pct>100)return false;
    running_=true;enabled_=enabled;issue_=nullptr;
    radios_=radios;start_=now;first_=pct;delay_=delay;
    saving_=s.saving_ms;light_=s.light_ms;blank_=s.blank_ms;
    wakes_=s.light_wakes;aborts_=s.light_aborts;glances_=s.motion_glances;
    for(unsigned i=0;i<16;++i)blocks_[i]=s.blocked_ms[i];
    return true;
}
bool BatteryTrials::finish(uint32_t now,int pct,const PowerLifecycleStats& s,uint8_t radios){
    if(!running_ || pct<0 || pct>100)return false;
    const uint32_t duration=elapsed(now);
    running_=false;
    if(issue_)return false;
    if(duration<900000u){issue_="Under 15 min";return false;}
    if(duration>=7u*86400000u){issue_="Over seven days";return false;}
    if(pct>first_){issue_="Battery increased";return false;}
    BatteryRun run;
    run.radios_start=radios_;run.radios_end=radios;
    run.elapsed=duration;run.first=first_;run.last=pct;run.delay_minutes=delay_;
    run.saving=s.saving_ms-saving_;run.light=s.light_ms-light_;run.blank=s.blank_ms-blank_;
    run.wakes=s.light_wakes-wakes_;run.aborts=s.light_aborts-aborts_;
    run.glances=s.motion_glances-glances_;
    for(unsigned i=0;i<16;++i){
        const auto duration_ms=s.blocked_ms[i]-blocks_[i];
        if(duration_ms>run.blocked){run.blocked=duration_ms;run.blocker=1u<<i;}
    }
    runs_[enabled_?1:0]=run;
    return true;
}

void power_last_denial(char* out,unsigned size,const PowerLifecycleStats& stats){
    if(!size)return;
    char reasons[152];
    power_blocks(reasons,sizeof(reasons),stats.last_denied);
    const auto radios=stats.last_denied_radios;
    snprintf(out,size,"%s%s%s%s%s%s%s%s%s",reasons,radios?" | Active":"",
        radios&256?" Wi-Fi (Auto, disconnected)":radios&1?" Wi-Fi":"",
        radios&128?" BLE (Auto, idle)":radios&2?" BLE":"",radios&4?" GPS":"",
        radios&8?" NFC":"",radios&16?" LoRa":"",
        radios&32?(radios&2?" BT controller":" BT controller only"):"",
        radios&64?(radios&1?" Wi-Fi driver":" Wi-Fi driver only"):"");
}
