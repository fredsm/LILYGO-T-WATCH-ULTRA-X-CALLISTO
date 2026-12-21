#include "boot_recovery.h"
#ifndef TWATCH_SIMULATOR
#include <esp_attr.h>
namespace {
constexpr uint32_t tag=0x42525400u;
RTC_NOINIT_ATTR uint32_t breadcrumb;
BootRisk previous=BootRisk::None;
}
void boot_risk_set(BootRisk risk){breadcrumb=tag|static_cast<uint8_t>(risk);}
void boot_risk_capture(){
    const uint32_t saved=breadcrumb;
    if(boot_recovery_active() && (saved&0xffffff00u)==tag &&
       (saved&0xffu)<=static_cast<uint8_t>(BootRisk::SmartLinkGatt))
        previous=static_cast<BootRisk>(saved&0xffu);
    boot_risk_set(BootRisk::None);
}
const char* boot_risk_previous(){
    switch(previous){
        case BootRisk::BleControllerInit:return "BLE controller init";
        case BootRisk::BleControllerEnable:return "BLE controller enable";
        case BootRisk::BleHostInit:return "BLE host init";
        case BootRisk::BleHostEnable:return "BLE host enable";
        case BootRisk::MouseGatt:return "Mouse GATT startup";
        case BootRisk::SmartLinkGatt:return "Smart Link GATT startup";
        case BootRisk::AutoWifi:return "WiFi autoconnect";
        default:return "-";
    }
}
#endif
