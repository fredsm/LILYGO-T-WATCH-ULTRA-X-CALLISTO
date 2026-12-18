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

// Global station power and bounded asynchronous connection. UI and other
// ordinary station clients share RadioManager admission; no forced takeover.
enum class WifiConnectionState : uint8_t { Idle, Connecting, Connected, Failed };
bool wifi_manager_powered();
bool wifi_manager_connected();
bool wifi_manager_set_powered(bool on);
// Idle driver transition only; safe for the radio lifecycle worker.
bool wifi_manager_apply_idle_power(bool on);
bool wifi_manager_connect(const char* ssid,const char* password,bool remember=true);
void wifi_manager_cancel_connect();
void wifi_manager_tick();
WifiConnectionState wifi_manager_connection_state();

// Worker-owned, bounded temporary network lease. Reuses a connected station;
// otherwise the WiFi service selects a permitted saved credential from Vault.
// Always close on the same worker, even on network/HTTP failure.
#include "radio_manager.h"
enum class WifiTemporaryResult : uint8_t { Connected, Disabled, Busy, NoCredentials, Timeout };
struct WifiTemporaryLease { RadioJob job=RadioJob::None; bool powered_here=false,connected_here=false; };
WifiTemporaryResult wifi_manager_open_temporary(RadioJob job,WifiTemporaryLease& lease,bool existing_only=false);
void wifi_manager_close_temporary(WifiTemporaryLease& lease);

// UI only. Bound reconnects for an existing auto-connect station while idle.
void wifi_manager_idle_link(bool idle,uint32_t now);
bool wifi_manager_unused_station();
uint32_t wifi_manager_idle_retries();
uint32_t wifi_manager_idle_retry_ms(uint32_t now); // UINT32_MAX when unscheduled
void wifi_manager_cancel_idle_retry();
void wifi_manager_link_reset(); // driver/worker notification, no UI operations
