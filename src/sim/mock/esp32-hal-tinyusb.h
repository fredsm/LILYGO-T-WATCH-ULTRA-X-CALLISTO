#pragma once
#include "hardware.hpp"
constexpr int RESTART_BOOTLOADER=0;
inline bool sim_bootloader_requested=false;
inline bool sim_bootloader_display_blank=false;
inline void usb_persist_restart(int){
    sim_bootloader_display_blank=!sim::hardware.watch.display_on() && sim::hardware.watch.brightness()==0;
    sim_bootloader_requested=true;
}
