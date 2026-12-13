#pragma once
#include <stdbool.h>
#include <stdint.h>
enum class PanelMode : uint8_t { AccessPoint, Lan };
// Start only from explicit on-watch authorization. LAN uses an existing STA.
enum class PanelAccess:uint8_t { Manage, ViewOnly };
bool webpanel_start_mode(PanelMode mode,PanelAccess access=PanelAccess::Manage,uint32_t max_minutes=30,uint32_t idle_minutes=5);
PanelAccess webpanel_access();
uint32_t webpanel_session_remaining_ms();
uint32_t webpanel_idle_remaining_ms();
bool webpanel_record_activity();
bool webpanel_extend_session(bool local=false);
bool webpanel_is_paused();
bool webpanel_resume();
// UI only. Clear the temporary URL immediately after encoding.
using PanelPairUrl=char[112];
bool webpanel_pair_issue(PanelPairUrl& url);
void webpanel_pair_revoke();
uint32_t webpanel_pair_remaining_ms();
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
