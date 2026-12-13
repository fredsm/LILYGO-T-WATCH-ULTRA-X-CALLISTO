#pragma once
#include <SD.h>
// Arduino-ESP32 2.0.x SDFS owns the FatFs physical drive number. Access
// its protected member via a pointer-to-member, never guessing a drive
// number (internal FFat may be mounted as another drive).
#ifndef TWATCH_SIMULATOR
struct SdDriveAccess:fs::SDFS {
    static uint8_t drive(fs::SDFS& card){return card.*(&SdDriveAccess::_pdrv);}
};
#endif
