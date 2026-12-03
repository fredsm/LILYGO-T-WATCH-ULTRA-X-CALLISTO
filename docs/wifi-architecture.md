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

## Phases 2–7 — consolidated tool inventory

- **WiFi** is a hub for Networks / Connect, LAN Devices (existing ping sweep
  and per-host port scanner), Network Diagnostics, Camera Service Discovery,
  and ARP Audit (read-only cached IP/MAC mappings).
- **WiFi Audit** contains explicit passive access-point snapshots, signature
  matches, persistent selection of the existing vendor/name signature groups,
  security-mode conflict review, Channel Activity, Packet Activity Waterfall,
  and Wireless Survey. The AP list reports WPA3 / transition mode when the
  scan reports them. Security conflicts are hints, not proof of a rogue AP.
  No new surveillance signatures, credential capture or automatic alerts
  are introduced. The existing passive BLE list can show a vendor match
  through the same pure classifier; BLE Activity is now a BLE Audit child.
- **Wireless Survey** uses the shared GPS lease and the shared bounded
  Scanner radio scheduler (WiFi default, optional BLE, alternating rather
  than simultaneous). A session lasts at most 60 seconds, stops when the
  screen closes or the device locks/sleeps, and writes WiGLE CSV to SD.
  Samples without a fresh valid fix are discarded instead of writing 0,0.
  GPS is acquired to establish a fix when the survey page opens and released
  on exit/lock/screen-off. Existing manual GPS ownership is preserved.
- **Scanner** retains its explicit bounded session and no longer stops other
  tools automatically. It refuses a busy/connected radio. Survey and
  ESP-NOW reserve the radio against background network jobs; packet monitors
  acquire a radio job and refuse to disconnect a station. ESP-NOW remains
  an explicit independent peer-communication tool.
- **Pet** awards XP from ordinary discovery counts; it never requests a radio
  or rewards authentication captures.
- Camera LAN discovery requires a connected authorized LAN and explicit Start.
  Credential attempts and targeted disruption were removed from the merged
  camera workflow. The deferred standalone security tools were not removed
  or expanded.
- Retired top-level entries Wardriver, Analyze, Flock, Cameras and Waterfall
  were removed from the tool registry, default order and shortcuts; merged
  functionality stays under the new hubs. Unknown old layout names are
  simply ignored by the existing parser, without aliases.

## Remaining limits

The access-point snapshot is bounded to 24 entries and does not expose PMF
capabilities or passive deauth-rate counters. The signature selector is for
the WiFi Audit view, not a background notification engine. ARP Audit shows
cached mappings (including the gateway IP when present), not a live ARP
spoofing detector. A full device validation, sustained survey testing, and
firmware CI are required before relying on the new radio lifecycle on hardware.
