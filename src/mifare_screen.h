#pragma once
#include <lvgl.h>

// Mifare reader UI: hold a card, shows UID / SAK / ATQA / type / sectors.
// Use physical Back. Worker must be pumped from loop().
void mifare_screen_create();
void mifare_screen_show();
void mifare_screen_stop();
bool mifare_screen_is_active();
bool mifare_screen_worker_ready();
void mifare_screen_worker();   // call from loop()
