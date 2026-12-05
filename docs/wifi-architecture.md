# WiFi architecture

## Current organization

- **WiFi** is a protected core hardware tool. Tools, Power/swipe navigation,
  and Quick Controls share the WiFi Manager's global power state. The existing
  scan/connect workflow is on the same screen as the power switch. Explicit
  passive scans work with the radio off and release temporary station power.
  Connect is bounded to 15 seconds; successful manual connections retain the
  existing local credential behavior. Auto-connect remains opt-in.
- **WiFi Networks / LAN** is an independently registered subtool of WiFi Audit for the connected LAN's existing
  host discovery, name resolution and Port Scan page. Connection is handled
  by core WiFi, not by this tool. Results from a different SSID/subnet are not
  offered as current LAN hosts.
- **WiFi Network Diagnostics** is the WiFi Audit read-only radio configuration
  screen (mode, MAC, channel, SSID, IP, RSSI and TX power).
- **WiFi Audit** is the parent folder for the existing AP snapshots, signature
  library, security-mode review, camera service discovery, cached ARP audit,
  Evil Twin, Pwn, Deauth, ARP MitM and WPA3 SAE. The latter tools retain their
  existing implementations; no operations have been added or expanded.
  Each registered child has independent policy and shortcut eligibility.
  Disabling the folder stops its registered children without disabling core WiFi.

`wifi_manager.h/.cpp` replaces the discovery-only manager and exposes common
station power, bounded discovery, asynchronous connection, cancellation and
status APIs. It coordinates with the existing Radio Manager lease and
WiFi/BLE exclusion policy. Ordinary station users can consume this manager;
specialized radio sessions continue to use their existing radio arbitration.
No network or radio session starts merely by visiting a screen.

Wardriver, Scanner and Analyze are separate cross-radio tools. Panel remains
deferred. The AP result table is bounded to 24 entries; signatures and cached
ARP mappings are observations, not proof of a security issue. Physical watch
validation is still required.
