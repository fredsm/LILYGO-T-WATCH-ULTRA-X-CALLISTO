# Wi-Fi consolidation

Target: a small set of tools with shared radio lifecycle and observation services.
Panel is explicitly outside this revision. Existing Deauth, ARP MitM, WPA3 SAE,
Pwn and Evil Twin implementations and layout references are retained pending a
separate review; no active testing changes are part of this phase.

## Phase 1 — discovery foundation

- The existing WiFi network list now uses `wifi_discovery_manager`, a UI-owned,
  asynchronous passive AP discovery service. The radio manager exposes its job
  in diagnostics and excludes conflicting background network jobs.
- Discovery refuses an existing promiscuous monitor, combined Scanner session,
  ESP-NOW session or AP mode rather than taking over the radio.
- If discovery brings up the radio, it turns it off after completion, stop,
  failure or timeout. If a station was already up it leaves that station alone.
- A 15-second deadline bounds the operation. Explicit stop, screen unload,
  lock, screen-off, tool disable and shutdown cancel discovery. A contested
  transition latches cancellation for the next UI tick.
- A bounded PSRAM result table retains SSID, BSSID, RSSI, channel and open/secured
  metadata, without storing credentials. The connection UI still manages
  explicit connection and the existing saved network behavior.

## Follow-on phases

1. WiFi Audit screen and a shared, read-only signature library.
2. Merge passive Flock, camera identification and rogue AP observations;
   distinguish wireless signature matching from authorized LAN diagnostics.
3. Move Wi-Fi channel activity and packet activity waterfall into Audit; BLE
   channel observations stay with BLE Audit.
4. GPS/SD survey recording with an explicit lifecycle and local export.
5. Refactor cross-radio Scanner and ESP-NOW coordination; Pet consumes
   discovery events rather than owning a radio.
6. Remove only superseded tools and their layout references after validation;
   keep deferred security tools and Panel unchanged.

Phase 1 intentionally does not change the layout or legacy tool internals.
The discovery manager is not yet a replacement for all promiscuous monitor
owners, the BLE scanner, or the station connection manager.
