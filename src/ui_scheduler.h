#pragma once
#include <stdint.h>

// Cooperative fallback for operations which still require the UI-owned buses
// or LVGL. Each pass selects at most one ready job and advances fairly,
// including when a job is temporarily ineligible (USB ownership/transition).
// A job is NOT preemptible: bus/storage managers must remove blocking calls.
class UiScheduler {
    unsigned cursor_ = 0;
public:
    template<class Ready>
    int next(unsigned count, Ready ready) {
        unsigned remaining=count;
        return nextInSlice(count,remaining,ready);
    }
    // Each candidate consumes one slot, even when gated. A completed
    // traversal stops without rescanning the prefix or moving the cursor.
    template<class Ready>
    int nextInSlice(unsigned count, unsigned& remaining, Ready ready) {
        while (count && remaining) {
            --remaining;
            unsigned i = cursor_ % count;
            cursor_ = (i + 1) % count;
            if (ready(i)) return static_cast<int>(i);
        }
        return -1;
    }
};

// PM5. UI-task only. The saving profile takes precedence over synthetic
// display activity from a motion glance. Real input exits Saving upstream.
enum class BackgroundProfile : uint8_t { Performance, Normal, Saving };

inline const char* background_profile_name(BackgroundProfile profile){
    return profile==BackgroundProfile::Saving ? "Saving" :
           profile==BackgroundProfile::Performance ? "Performance" : "Normal";
}

struct BackgroundPolicy {
    BackgroundProfile profile;
    static constexpr BackgroundPolicy select(bool saving, bool reducePolling, bool demand) {
        return {saving && reducePolling ? BackgroundProfile::Saving :
                demand ? BackgroundProfile::Performance : BackgroundProfile::Normal};
    }
    constexpr uint32_t batteryMs() const {
        return profile == BackgroundProfile::Saving ? 30000u : 5000u;
    }
    static constexpr uint32_t savingSyncMs = 1000;
    constexpr uint32_t idleSyncMs() const {
        return profile == BackgroundProfile::Saving ? savingSyncMs :
               profile == BackgroundProfile::Performance ? 100u : 250u;
    }
    static constexpr uint32_t statusMs = 1000;
    static constexpr uint32_t alarmMs = 1000;
    static constexpr uint32_t wardriverMs = 1000;
    static constexpr uint32_t dragStatusMs = 1500;
    static constexpr uint32_t dragJobMs = 40;
    static constexpr uint32_t sliceMs = 4;
};

// Bound a cooperative wait by the earliest service due. One tick minimum
// keeps the UI task from starving lower-priority workers on overdue work.
struct BackgroundWait {
    uint32_t ms;
    constexpr explicit BackgroundWait(bool slowLink) : ms(slowLink ? 50u : 20u) {}
    constexpr void limit(uint32_t remaining){
        if(remaining < ms)ms=remaining ? remaining : 1u;
    }
    static constexpr uint32_t remaining(uint32_t now,uint32_t last,uint32_t interval){
        const uint32_t age=now-last;
        return age>=interval ? 0u : interval-age;
    }
};

// Elapsed time survives millis() rollover. Always use the current interval
// so a wake does not have to wait for the old saving deadline.
class BackgroundInterval {
    uint32_t last_ = 0;
    bool started_ = false;
public:
    constexpr uint32_t remaining(uint32_t now,uint32_t interval) const {
        return started_ ? BackgroundWait::remaining(now,last_,interval) : 0u;
    }
    constexpr bool take(uint32_t now, uint32_t interval, bool urgent = false) {
        if (started_ && !urgent && uint32_t(now - last_) < interval) return false;
        last_ = now;
        started_ = true;
        return true;
    }
};

// Only the scheduled API scan joins the saving pass. Completion processing
// still runs every loop. Urgent time sync never moves the periodic anchor.
struct BackgroundMaintenance {
    BackgroundInterval saving;
    BackgroundInterval awake;
    constexpr bool begin(uint32_t now, bool savingMode){
        return !savingMode || saving.take(now,BackgroundPolicy::savingSyncMs);
    }
    constexpr bool syncDue(uint32_t now, BackgroundPolicy policy, bool grouped, bool urgent){
        if(policy.profile==BackgroundProfile::Saving)return grouped || urgent;
        return awake.take(now,policy.idleSyncMs(),urgent);
    }
    constexpr uint32_t remaining(uint32_t now, BackgroundPolicy policy) const {
        return (policy.profile==BackgroundProfile::Saving ? saving : awake).remaining(now,policy.idleSyncMs());
    }
};
