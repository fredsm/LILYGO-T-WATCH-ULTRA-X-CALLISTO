#pragma once
#include "nfc_manager.h"
#include <LilyGoLib.h>

// UI-task only; caller must hold the specified owner. No extra poller or
// driver is created. The same discovery settings are used by all callers.
bool nfc_begin_poll(NfcOwner owner,bool all_technologies,void (*notify)(rfalNfcState));
bool nfc_classic_sak(uint8_t sak);
