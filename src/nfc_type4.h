#pragma once
#include "nfc_profiles.h"
#include <stddef.h>
#include <stdint.h>

// Read-only NFC Forum Type 4 NDEF application. This protocol layer has no
// RFAL dependency and never accepts arbitrary card identity or command scripts.
class NfcType4 {
public:
    static constexpr unsigned FileSize=256;
    static constexpr unsigned MaxRead=240;
    static constexpr unsigned ReplySize=MaxRead+2;
    bool load(const NfcProfile& profile);
    void reset(); // new reader activation
    size_t exchange(const uint8_t* apdu,size_t length,uint8_t* reply,size_t capacity);
private:
    uint8_t file[FileSize]={};
    bool loaded=false,selected=false;
    uint16_t selected_file=0;
};
