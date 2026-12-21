#pragma once
// Retired unauthenticated link facade; kept for Threat Radar lifecycle and
// status callers until the new BLE Smart Link Manager is implemented.
bool phone_link_start();
void phone_link_stop();
bool phone_link_active();
bool phone_link_connected();
void phone_link_bg_tick();
