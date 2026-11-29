#include "snapshots.h"
namespace twatch::sdk {
bool Snapshots::publish(const tw_power_snapshot& s) {
    if (s.battery_percent < -1 || s.battery_percent > 100 || s.charging>1 ||
        s.screen_off>1 || s.locked>1 || s.sleeping>1 ||
        (s.cpu_mhz!=0 && s.cpu_mhz!=80 && s.cpu_mhz!=160 && s.cpu_mhz!=240)) return false;
    return update(power_,s);
}
bool Snapshots::publish(const tw_time_snapshot& s) { return update(time_,s); }
bool Snapshots::publish(const tw_gps_snapshot& s) {
    if (s.valid_fix>1 || s.latitude_e7<-900000000 || s.latitude_e7>900000000 ||
        s.longitude_e7<-1800000000 || s.longitude_e7>1800000000) return false;
    auto value=s;
    if (!value.valid_fix) value.latitude_e7=value.longitude_e7=0;
    return update(gps_,value);
}
bool Snapshots::publish(const tw_sensor_snapshot& s) {
    if (s.valid_mask&~1u) return false;
    auto value=s;
    if (!value.valid_mask) for (auto& axis : value.acceleration_mg) axis=0;
    return update(sensors_,value);
}
bool Snapshots::publish(const tw_diagnostics_snapshot& s) {
    if (s.core_load[0]<-1 || s.core_load[0]>100 || s.core_load[1]<-1 || s.core_load[1]>100 ||
        s.internal_largest>s.internal_free || s.internal_min>s.internal_free) return false;
    return update(diagnostics_,s);
}
tw_status Snapshots::power(tw_owner o,uint64_t now,uint32_t age,tw_power_snapshot& v) const {
    return read(power_,TW_PERM_POWER_READ,o,now,age,v);
}
tw_status Snapshots::time(tw_owner o,uint64_t now,uint32_t age,tw_time_snapshot& v) const {
    return read(time_,TW_PERM_TIME_READ,o,now,age,v);
}
tw_status Snapshots::gps(tw_owner o,uint64_t now,uint32_t age,tw_gps_snapshot& v) const {
    return read(gps_,TW_PERM_GPS_READ,o,now,age,v);
}
tw_status Snapshots::sensors(tw_owner o,uint64_t now,uint32_t age,tw_sensor_snapshot& v) const {
    return read(sensors_,TW_PERM_SENSORS_READ,o,now,age,v);
}
tw_status Snapshots::diagnostics(tw_owner o,uint64_t now,uint32_t age,tw_diagnostics_snapshot& v) const {
    return read(diagnostics_,TW_PERM_DIAGNOSTICS,o,now,age,v);
}
} // namespace twatch::sdk
