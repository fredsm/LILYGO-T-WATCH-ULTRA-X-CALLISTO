#pragma once
#include "nfc_profiles.h"

enum class NfcEmulatorState : uint8_t { Idle, Waiting, Active, Unsupported, Busy, Error, Timeout };
bool nfc_emulator_start(const NfcProfile& profile);
void nfc_emulator_stop();
void nfc_emulator_tick();
bool nfc_emulator_running();
NfcEmulatorState nfc_emulator_state();
const char* nfc_emulator_status();
