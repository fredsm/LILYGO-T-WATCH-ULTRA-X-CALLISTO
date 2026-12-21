#pragma once
#include <stdint.h>

// Any anomalous reset boots with optional Wi-Fi and add-on autostart
// suppressed for this session. Manual starts remain available. In particular,
// a normal restart, cold boot, and deep sleep wake retain normal behavior.
enum class BootCause { Normal, Panic, Watchdog, Brownout };
constexpr bool boot_recovery_required(BootCause cause){return cause!=BootCause::Normal;}
#ifndef TWATCH_SIMULATOR
#include <esp_system.h>
inline BootCause boot_cause(){
    switch(esp_reset_reason()){
        case ESP_RST_PANIC:return BootCause::Panic;
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:return BootCause::Watchdog;
        case ESP_RST_BROWNOUT:return BootCause::Brownout;
        default:return BootCause::Normal;
    }
}
#else
inline BootCause boot_cause(){return BootCause::Normal;}
#endif
inline bool& boot_recovery_flag(){static bool flag=false;return flag;}
inline void boot_recovery_begin(){boot_recovery_flag()=boot_recovery_required(boot_cause());}
inline bool boot_recovery_active(){return boot_recovery_flag();}
inline const char* boot_recovery_description(){
    if(!boot_recovery_active())return "Normal startup";
    switch(boot_cause()){
        case BootCause::Panic:return "Recovery: previous panic; autostart paused";
        case BootCause::Watchdog:return "Recovery: previous watchdog; autostart paused";
        case BootCause::Brownout:return "Recovery: previous brownout; autostart paused";
        default:return "Recovery: autostart paused";
    }
}

// A single RTC-retained breadcrumb identifies the last in-flight risky
// startup operation if the processor resets before it can return an error.
// This is evidence of timing, not a claim that the operation caused the reset.
enum class BootRisk : uint8_t { None, BleControllerInit, BleControllerEnable,
    BleHostInit, BleHostEnable, MouseGatt, AutoWifi, SmartLinkGatt };
#ifndef TWATCH_SIMULATOR
void boot_risk_set(BootRisk risk);
void boot_risk_capture();
const char* boot_risk_previous();
#else
inline void boot_risk_set(BootRisk){}
inline void boot_risk_capture(){}
inline const char* boot_risk_previous(){return "-";}
#endif
