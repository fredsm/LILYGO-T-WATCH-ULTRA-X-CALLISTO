#pragma once
#include <stdbool.h>
#include <stdint.h>
enum class PanelMode : uint8_t { AccessPoint, Lan };
// Start only from explicit on-watch authorization. LAN uses an existing STA.
bool webpanel_start_mode(PanelMode mode);
void webpanel_stop();
bool webpanel_is_running();
void webpanel_tick();
PanelMode webpanel_mode();
const char* webpanel_ssid();
const char* webpanel_address();
const char* webpanel_password();
const char* webpanel_token();
const char* webpanel_fingerprint();
const char* webpanel_status();
