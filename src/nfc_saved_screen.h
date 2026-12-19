#pragma once
void nfc_saved_screen_show();
struct NfcProfile;
bool nfc_saved_screen_prefill(const NfcProfile&);
void nfc_saved_screen_resume();
bool nfc_saved_screen_is_active();
void nfc_saved_screen_stop();
bool nfc_saved_screen_back();
