#pragma once
#include "watch.hpp"
namespace sim {
// Shared, volatile fixtures. No host devices or network connections are used.
struct Hardware {
    Watch watch;
    bool sd_ready=true, gps_fix=true, mouse_connected=true;
    int satellites=8;
    double gps_lat=35.0,gps_lon=-80.0,gps_speed=0,gps_course=0;
    unsigned core_load[2]={10,10}; // injected demand, not host CPU utilization
    Hardware(){watch.set_battery(75);}
    void reset_inputs(){
        watch.set_battery(75);watch.set_charging(false);watch.set_usb_power(false);watch.set_usb_host(false);
        watch.set_brightness(255);watch.set_display_on(true);
        mouse_connected=true;sd_ready=true;gps_fix=true;satellites=8;gps_lat=35.0;gps_lon=-80.0;gps_speed=gps_course=0;core_load[0]=core_load[1]=10;
    }
};
inline Hardware hardware;
}
