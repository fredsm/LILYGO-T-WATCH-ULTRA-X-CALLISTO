#pragma once
#include "owner_registry.h"
#include <twatch/services.h>

namespace twatch::sdk {
// Cached, read-only, typed service boundary; only host adapters publish.
// No read starts a radio, wakes hardware, or changes CPU/power state.
class Snapshots {
public:
    explicit Snapshots(const OwnerRegistry& owners) : owners_(owners) {}
    bool publish(const tw_power_snapshot&);
    bool publish(const tw_time_snapshot&);
    bool publish(const tw_gps_snapshot&);
    bool publish(const tw_sensor_snapshot&);
    bool publish(const tw_diagnostics_snapshot&);
    tw_status power(tw_owner, uint64_t now, uint32_t max_age, tw_power_snapshot&) const;
    tw_status time(tw_owner, uint64_t now, uint32_t max_age, tw_time_snapshot&) const;
    tw_status gps(tw_owner, uint64_t now, uint32_t max_age, tw_gps_snapshot&) const;
    tw_status sensors(tw_owner, uint64_t now, uint32_t max_age, tw_sensor_snapshot&) const;
    tw_status diagnostics(tw_owner, uint64_t now, uint32_t max_age, tw_diagnostics_snapshot&) const;
    void invalidate_time() {time_={};}
    void invalidate_diagnostics() {diagnostics_={};}
    void invalidate_sensors() {sensors_={};}
    void invalidate() { power_={}; time_={}; gps_={}; sensors_={}; diagnostics_={}; }
private:
    template<class T> struct Sample { T value{}; bool valid=false; };
    const OwnerRegistry& owners_;
    Sample<tw_power_snapshot> power_{};
    Sample<tw_time_snapshot> time_{};
    Sample<tw_gps_snapshot> gps_{};
    Sample<tw_sensor_snapshot> sensors_{};
    Sample<tw_diagnostics_snapshot> diagnostics_{};
    template<class T> static bool update(Sample<T>& sample, const T& value) {
        if (sample.valid && value.sample_ms < sample.value.sample_ms) return false;
        sample={value,true}; return true;
    }
    template<class T> tw_status read(const Sample<T>& sample, tw_permissions permission,
            tw_owner owner, uint64_t now, uint32_t max_age, T& out) const {
        out={};
        auto rc=owners_.authorize(owner,permission);
        if (rc!=TW_OK) return rc;
        if (!sample.valid || sample.value.sample_ms>now || now-sample.value.sample_ms>max_age) return TW_UNAVAILABLE;
        out=sample.value; return TW_OK;
    }
};
} // namespace twatch::sdk
