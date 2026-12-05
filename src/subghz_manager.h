#pragma once
#include <stdint.h>
#include <stddef.h>

// SX1262 operations are owned by the UI task. Existing mesh and Pager
// consumers participate in admission; no consumer may retune another.
enum class SubGhzOwner : uint8_t { None, LoRa, SubGhz, Scanner, Observation };
// UI-owned physical rail, independent of modem session.
void sx1262_power_boot_off();
bool sx1262_powered();
bool sx1262_power_acquire();
void sx1262_power_release_if_idle();
bool subghz_busy(SubGhzOwner requester=SubGhzOwner::None);
bool subghz_active();
const char* subghz_owner_name();
int16_t subghz_begin(SubGhzOwner, bool lora, float freq, int sf, float bw,
                     int cr, float bitrate, float deviation, float rxBw,
                     bool gaussian, int power, uint8_t sync=0x12);
void subghz_release(SubGhzOwner);
bool subghz_owns(SubGhzOwner);
int16_t subghz_start_tx(SubGhzOwner, const uint8_t*, size_t);
void subghz_poll(SubGhzOwner);
struct SubGhzReading {
    uint32_t packets;
    float rssi, snr;
    bool transmitting;
    int16_t result;
    char payload[97]; // hex, first 32 bytes
};
SubGhzReading subghz_reading(SubGhzOwner);
