#pragma once
#include "wifi_discovery_manager.h"
// Pure observation helpers; matches are hints, not identification.
const char* wifi_audit_signature(const WifiDiscoveryNetwork& network);
bool wifi_audit_security_conflict(const WifiDiscoveryNetwork& a,const WifiDiscoveryNetwork& b);

// Selection is for this read-only audit view. Existing detectors retain
// their independent settings; no background scan is started by a selection.
constexpr unsigned WIFI_SIGNATURE_GROUP_COUNT=8;
constexpr uint32_t WIFI_SIGNATURE_GROUP_ALL=(1u<<WIFI_SIGNATURE_GROUP_COUNT)-1;
const char* wifi_audit_group_name(unsigned index);
uint32_t wifi_audit_groups();
bool wifi_audit_set_groups(uint32_t mask);
bool wifi_audit_signature_selected(const char* label);
