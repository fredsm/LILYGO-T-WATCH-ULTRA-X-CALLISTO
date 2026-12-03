#pragma once
#include <stdint.h>
// RX only. The SX1262 cannot listen to two modulation profiles simultaneously.
struct RadioSelection {
    bool wifi=true, ble=true, lora=false, fsk=false;
    float frequency=915;
    int sf=7;
    float bandwidth=125;
    bool gaussian=true;
    uint8_t sync=0x12;
    bool any() const {return wifi||ble||lora||fsk;}
};
struct RadioObservation {
    uint32_t wifi=0,ble=0,lora=0,fsk=0;
    float lora_rssi=0,lora_snr=0,fsk_rssi=0;
};
