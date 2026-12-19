#pragma once
#include <lvgl.h>
#include "nfc_manager.h"

void nfc_write_screen_create();
void nfc_write_screen_show();
bool nfc_write_screen_is_active();
bool nfc_write_screen_worker_ready();
void nfc_write_screen_worker(); // call from loop() — no-op when idle

void nfc_write_screen_stop(NfcReadStatus reason=NfcReadStatus::Cancelled);
void nfc_write_screen_hidden();

struct NfcProfile;
bool nfc_write_screen_prefill(const NfcProfile&,bool from_reader=false);
bool nfc_write_screen_return_saved();
