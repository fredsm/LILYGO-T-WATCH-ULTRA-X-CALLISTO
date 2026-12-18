#pragma once
#include <stdint.h>

// Operating mode is independent of display and driver transitions.
enum class PowerMode : uint8_t { Awake, Saving, DeepSleep };
inline const char* power_mode_name(PowerMode mode){
    return mode==PowerMode::Saving?"Power Saving":mode==PowerMode::DeepSleep?"Deep Sleep":"Awake";
}

// UI-owned state machine. A poll never waits for a resource; the caller
// requests shutdown once, then checks acknowledgement on later UI ticks.
enum class PowerStage : uint8_t { Awake, ScreenOff, LightSleep, Stopping, FinalStorage, Draining, Drivers, DeepSleep };
enum PowerBlock : uint32_t {
    BlockRadio=1u<<0, BlockAudio=1u<<1, BlockStorage=1u<<2,
    BlockDisplay=1u<<3, BlockSpi=1u<<4, BlockI2c=1u<<5,
    BlockPeripheral=1u<<6, BlockDeadline=1u<<7, BlockUsb=1u<<8,
    BlockMotion=1u<<9, BlockIrq=1u<<10, BlockDriver=1u<<11, BlockAddon=1u<<12,
    BlockPanel=1u<<13, BlockUsbHost=1u<<14, BlockJob=1u<<15
};
enum class WakeReason : uint8_t { None, Pin, Timer, Alarm, Snooze, ClockCheck, Motion, Back, Touch, Power, Other, Failed, LoRa, NfcExpiry, ApiSchedule, Background };
inline const char* wake_name(WakeReason reason){
    static const char* const names[]={"None","PIN lock","Timer","Alarm","Snooze","Clock check",
        "Motion","Back","Touch","Power","Other IRQ","Sleep failed","LoRa RX","NFC expiry","API schedule","Background"};
    return names[static_cast<unsigned>(reason)];
}
struct WakePlan {
    WakeReason reason=WakeReason::None;
    uint32_t ms=UINT32_MAX;
    uint8_t grouped=0;
    void consider(WakeReason source,uint32_t remaining){
        if(remaining<ms){reason=source;ms=remaining;grouped=0;}
    }
    // Leave imminent deadlines to normal UI servicing.
    bool blocked() const {return ms<=1000;}
};
// UI-owned providers publish cached relative deadlines. Jobs continue to run
// in their normal scheduler after resume, never inside the sleep transaction.
class BackgroundDeadlines {
    WakePlan earliest_;
    uint32_t times_[16]{};
    uint32_t latest_=UINT32_MAX;
    unsigned count_=0;
    bool overflow_=false;
public:
    void add(uint32_t remaining,WakeReason reason=WakeReason::Background,uint32_t slack=0){
        if(remaining==UINT32_MAX)return;
        earliest_.consider(reason,remaining);
        if(count_==sizeof(times_)/sizeof(times_[0])){overflow_=true;return;}
        times_[count_++]=remaining;
        if(slack>5000)slack=5000;
        if(slack<UINT32_MAX-remaining && remaining+slack<latest_)latest_=remaining+slack;
    }
    uint32_t earliest() const {return earliest_.ms;}
    void apply(WakePlan& plan) const {
        if(earliest_.ms>=plan.ms)return; // exact system deadlines win ties
        uint32_t target=earliest_.ms;
        // Never postpone due work, cross a hard deadline or chain slack.
        // Under capacity pressure keep the original earliest wake.
        if(!overflow_ && !earliest_.blocked()){
            for(unsigned i=0;i<count_;++i)
                if(times_[i]>target && times_[i]<=latest_ && times_[i]<plan.ms)target=times_[i];
        }
        plan.consider(earliest_.reason,target);
        if(!overflow_)for(unsigned i=0;i<count_;++i)if(times_[i]<=target)++plan.grouped;
    }
};
class WakeRegistry {
public:
    using Provider=void(*)(BackgroundDeadlines&,uint32_t);
    bool attach(Provider provider){
        if(!provider)return false;
        for(auto p:providers_)if(p==provider)return true;
        for(auto &p:providers_)if(!p){p=provider;return true;}
        return false;
    }
    void detach(Provider provider){for(auto &p:providers_)if(p==provider)p=nullptr;}
    void plan(WakePlan& exact,uint32_t now) const {
        BackgroundDeadlines jobs;
        for(auto p:providers_)if(p)p(jobs,now);
        jobs.apply(exact);
    }
private:
    Provider providers_[8]{};
};
constexpr uint32_t snooze_remaining(uint32_t until,uint32_t now){
    return int32_t(until-now)>0 ? until-now : 0;
}
inline void plan_daily_alarm(WakePlan& plan,int hour,int minute,int second,
                             int alarm_hour,int alarm_minute,bool fired_today){
    int delta=((alarm_hour-hour)*60+alarm_minute-minute)*60-second;
    if(!fired_today && delta<=0 && delta>-60){plan.consider(WakeReason::Alarm,0);return;}
    if(delta<0 || fired_today)delta+=86400;
    // Periodically resync the RTC and local zone across DST changes.
    if(delta>900)plan.consider(WakeReason::ClockCheck,900000);
    else plan.consider(WakeReason::Alarm,uint32_t(delta)*1000);
}
struct PowerOptions {
    uint32_t minutes=15;
    bool polling=true, wifi=true, bluetooth=true, adaptive_cpu=false, nfc=true, gps=true, lora_rx=false;
    static constexpr bool valid(uint32_t m){
        return m==1 || m==5 || m==15 || m==30 || m==60;
    }
    uint32_t delay() const {return minutes*60000u;}
};
// USB power alone is not a blocker. Leave a newly observed supply awake
// long enough for a PC to enumerate CDC/MSC, and retain active host sessions.
// Separate USB SD ownership is always checked, even without VBUS.
class UsbSleepGuard {
    bool powered_=false, settled_=false;
    uint32_t attached_at_=0;
public:
    static constexpr uint32_t enumeration_ms=5000;
    bool observe(bool powered,bool host,uint32_t now){
        if(!powered){powered_=settled_=false;return false;}
        if(!powered_){powered_=true;settled_=false;attached_at_=now;}
        if(uint32_t(now-attached_at_)>=enumeration_ms)settled_=true;
        return host||!settled_;
    }
    bool host_blocks(bool host)const{return powered_&&host;}
    bool power_present()const{return powered_;}
};
struct PowerDecision {
    bool sleep=false, modem=false, slow=false;
};
struct IdleSleepPolicy {
    static constexpr uint32_t delay_ms=15u*60u*1000u;
    static constexpr bool can_sleep(uint32_t blockers,bool grace_elapsed){
        return grace_elapsed && blockers==0;
    }
    static constexpr bool can_reduce_polling(uint32_t blockers){
        return blockers && !(blockers & ~(BlockMotion|BlockRadio));
    }
    static constexpr bool due(uint32_t now,uint32_t last,bool enabled,uint32_t delay=delay_ms){
        return enabled && uint32_t(now-last)>=delay;
    }
    // Never disables only the display timer. Preserve the saved preference.
    static constexpr bool should_blank(uint32_t now,uint32_t last,uint32_t timeout,
                                       bool enabled,uint32_t delay=delay_ms){
        return (timeout && uint32_t(now-last)>=timeout) || due(now,last,enabled,delay);
    }
    // The radio manager retains ownership. Independent leases (e.g. GPS)
    // can veto CPU sleep without preventing an idle station saving power.
    static PowerDecision decide(const PowerOptions& options,uint32_t blocks,bool grace,
                                bool station,bool bluetooth){
        PowerDecision d;
        if(blocks&(BlockPanel|BlockUsb|BlockJob|BlockDriver|BlockAddon))return d;
        d.sleep=can_sleep(blocks,grace);
        d.modem=options.wifi && station;
        d.slow=options.polling && can_reduce_polling(blocks) &&
            ((station && options.wifi) || (bluetooth && options.bluetooth) || (!(blocks&BlockRadio) && (blocks&BlockMotion)));
        return d;
    }
};
struct BatteryPoint {uint32_t at=0; int percent=-1; bool charging=false;};
// Count once per window starting at the first event. No timer or recovery
// action is attached to these observations. All updates run on the UI task.
struct PowerBurst {
    uint32_t start=0;
    uint8_t count=0;
    bool event(uint32_t now,uint32_t window,uint8_t threshold){
        if(!count || uint32_t(now-start)>=window){start=now;count=0;}
        if(count>=threshold)return false;
        return ++count==threshold;
    }
};

struct PowerLifecycleStats {
    uint32_t short_sleep_bursts=0, frequent_wakes=0, touch_low_skips=0;
    WakeReason burst_source=WakeReason::None;
    bool motion_glance=false;
    uint32_t lora_sleeps=0,lora_wakes=0,lora_errors=0;
    uint32_t motion_glances=0, saving_entries=0, motion_cpu_wakes=0;
    uint32_t last_denied=0, last_denied_radios=0, denied_periods=0;
    int last_sleep_error=0;
    uint32_t motion_display_requests=0,motion_display_restores=0;
    uint32_t motion_panel_ms=0, motion_panel_max_ms=0, scheduled_wakes=0, grouped_wakes=0;
    BatteryPoint history[8]{};
    unsigned history_count=0;
    WakePlan next{};
    WakeReason last_wake=WakeReason::None;
    PowerMode mode=PowerMode::Awake;
    uint64_t awake_ms=0, saving_ms=0, light_ms=0, blank_ms=0;
    uint32_t idle_remaining=0, prior_blocks=0, gps_owners=0;
    uint64_t blocked_ms[16]={};
    bool modem=false, slow=false;
    bool wifi_enabled=false,wifi_eligible=false,wifi_connected=false;
    uint32_t wifi_retry_ms=UINT32_MAX;
    const char* wifi_mode="Off";
    const char* wifi_requested="Inactive";
    const char* wifi_actual="Inactive";
    const char* wifi_consumer="None";
    const char* wifi_last_demand="None";
    const char* wifi_last_error="None";
    const char* wifi_state="Inactive";
    const char* wifi_reason="Normal";
    const char* wifi_last_wake="Normal";
    uint32_t wifi_reductions=0,wifi_restores=0,wifi_failures=0,wifi_reconnects=0;
    uint64_t wifi_reduced_ms=0, wifi_normal_ms=0, wifi_performance_ms=0;
    uint32_t wifi_cooldown_ms=0, wifi_fallback_ms=0, wifi_fallbacks=0;
    uint16_t wifi_listen_beacons=0;
    const char *nfc_state="Inactive", *nfc_consumer="None";
    const char *ble_consumer="None", *ble_state="Inactive", *ble_operation="Inactive";
    uint64_t ble_normal_ms=0,ble_performance_ms=0,ble_reduced_ms=0;
    uint32_t ble_slow_adverts=0,ble_entries=0,ble_restores=0,ble_failures=0,ble_cooldown_ms=0;
    char owners[160]={};
    PowerStage stage=PowerStage::Awake;
    uint32_t blockers=0, last_idle_blockers=0, shutdown_blockers=0, shutdown_ms=0,
             last_shutdown_ms=0, last_shutdown_blockers=0, light_entries=0, light_wakes=0,
             light_aborts=0, last_light_ms=0, max_drain_ms=0;
};
class PowerLifecycle {
public:
    static constexpr uint32_t idle_grace_ms=5000;
    PowerMode mode() const {return stats_.mode;}
    void saving(bool active,uint32_t now);
    void screen(bool off,uint32_t now,bool glance=false);
    bool idle_due(uint32_t now) const;
    void idle_blocked(uint32_t blockers,uint32_t radios=0){
        if(stats_.stage!=PowerStage::ScreenOff)return;
        if(blockers){
            if(!stats_.last_idle_blockers)++stats_.denied_periods;
            stats_.last_denied=blockers;
            stats_.last_denied_radios=radios;
        }
        stats_.blockers=stats_.last_idle_blockers=blockers;
    }
    void touch_low(){++stats_.touch_low_skips;}
    void sleep_error(int error){stats_.last_sleep_error=error;}
    PowerStage stage() const {return stats_.stage;}
    uint32_t shutdown_blocks() const {return stats_.shutdown_blockers;}
    uint32_t shutdown_duration(uint32_t now) const {
        return shutting_ && stats_.stage!=PowerStage::DeepSleep?now-shutdown_at_:stats_.shutdown_ms;
    }
    uint32_t blockers() const {return stats_.blockers;}
    void sample_battery(uint32_t at,int percent,bool charging);
    void observe(uint32_t blocks,uint32_t now);
    void begin_shutdown(uint32_t now);
    void cancel_shutdown(); // abort an explicit restart safely; never force busy resources
    // True only when this stage's blockers are clear. No forced timeout.
    bool advance(uint32_t blockers,uint32_t now);
    void light_enter(uint32_t now);
    void light_exit(uint32_t now,bool slept,WakeReason reason=WakeReason::Other,uint8_t grouped=0);
    void reboot();
    PowerLifecycleStats snapshot(uint32_t now) const;
private:
    PowerLifecycleStats stats_{};
    PowerBurst rapid_,frequent_;
    uint32_t saving_at_=0, off_at_=0, shutdown_at_=0, light_at_=0;
    uint32_t observed_at_=0, observed_=0;
    bool shutting_=false, blank_=false;
    uint32_t blank_at_=0;
};
void power_blocks(char* out,unsigned size,uint32_t mask,const uint64_t* durations=nullptr);
const char* power_stage_name(PowerStage stage);
void power_last_denial(char* out,unsigned size,const PowerLifecycleStats& stats);

// PM12. The two completed runs and the active baseline live in RAM only.
struct BatteryRun {
    uint32_t elapsed=0, saving=0, light=0, blank=0;
    uint32_t wakes=0, aborts=0, glances=0, blocked=0;
    uint16_t blocker=0;
    uint8_t first=0, last=0, delay_minutes=0;
    uint8_t radios_start=0,radios_end=0;
    // Tenths of a percentage point per hour. Suppress noisy short trials.
    constexpr int rate() const {
        return elapsed>=3600000u && first>=last+2 ?
            int((uint64_t(first-last)*36000000u+elapsed/2)/elapsed) : -1;
    }
};
void power_trial_radios(char* out,unsigned size,uint8_t mask);
class BatteryTrials {
    uint32_t start_=0;
    uint64_t saving_=0, light_=0, blank_=0, blocks_[16]={};
    uint32_t wakes_=0, aborts_=0, glances_=0;
    uint8_t first_=0, delay_=0, radios_=0;
    bool running_=false, enabled_=false;
    const char* issue_=nullptr;
    BatteryRun runs_[2]{};
public:
    bool active() const {return running_;}
    bool enabled() const {return enabled_;}
    uint32_t elapsed(uint32_t now) const {return running_ ? now-start_ : 0;}
    const char* issue() const {return issue_;}
    const BatteryRun& result(bool enabled) const {return runs_[enabled?1:0];}
    void flag(const char* reason){if(running_ && !issue_)issue_=reason;}
    void cancel(){running_=false;issue_=nullptr;}
    bool start(uint32_t now,int pct,bool enabled,uint32_t delay,const PowerLifecycleStats& s,uint8_t radios=0);
    bool finish(uint32_t now,int pct,const PowerLifecycleStats& s,uint8_t radios=0);
};
