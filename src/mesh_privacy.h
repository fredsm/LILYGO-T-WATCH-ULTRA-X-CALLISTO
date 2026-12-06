#pragma once
#include <stdint.h>

// Only explicit on-watch choices in internal NVS can enable sharing.
// An imported or old SD configuration must never enable transmissions.
struct MeshPrivacySettings {
    bool identity=false,telemetry=false,position=false;
    uint8_t identity_interval=2,telemetry_interval=2,position_interval=2;
};
constexpr uint32_t mesh_announce_intervals[]={60000,300000,600000,900000};
constexpr uint32_t mesh_position_intervals[]={0,30000,120000,300000,600000,1200000,3600000};
MeshPrivacySettings mesh_privacy_load();
bool mesh_privacy_save(const MeshPrivacySettings& settings);
