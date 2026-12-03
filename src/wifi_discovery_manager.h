#pragma once
#include <stdint.h>
#include <stddef.h>

// UI-thread service for bounded, read-only AP discovery. Does not connect to
// networks or retain credentials. Results remain available until the next scan.
struct WifiDiscoveryNetwork {
    char ssid[33];
    uint8_t bssid[6];
    int32_t rssi;
    uint8_t channel;
    bool open;
    uint8_t auth;
};
enum class WifiDiscoveryState : uint8_t { Idle, Running, Complete, Cancelled, Failed };
constexpr uint32_t WIFI_DISCOVERY_TIMEOUT_MS = 15000;
constexpr size_t WIFI_DISCOVERY_CAPACITY = 24;
bool wifi_discovery_start();
void wifi_discovery_tick();
void wifi_discovery_stop();
WifiDiscoveryState wifi_discovery_state();
size_t wifi_discovery_count();
const WifiDiscoveryNetwork* wifi_discovery_network(size_t index);

uint32_t wifi_discovery_total_observations();
