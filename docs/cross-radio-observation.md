# Cross-radio observation tools

Wardriver, Analyze and Scanner are independent top-level tools in the built-in
layout and Tools Manager. WiFi Audit retains AP, signature and security review;
BLE Audit retains advertisement/signature review and GATT tools.

All three observation tools have an explicit radio selector and a bounded
60-second receive session. No scan starts on opening a tool. Wardriver requires
an explicit GPS lease, a fresh fix and SD storage before Start. Its device
observations continue to use the WiGLE-compatible CSV; matching SX1262 packet
counts, signal metrics, receive profile and receiver coordinates are stored
separately in /Wardrive/RF_*.csv. These coordinates are the watch's location,
not an estimated transmitter location. No SX1262 payload is exposed or stored.

The ESP32's Wi-Fi beacon and BLE passive-scan slices alternate; the SX1262
can receive alongside an ESP32 slice. When both LoRa and FSK/GFSK are selected,
the SX1262 alternates profiles, never listening to both simultaneously. Sessions
refuse an occupied radio instead of stopping unrelated mesh/Pager consumers.
The observation owner is not permitted to transmit. Leaving the screen,
locking or turning the display off stops the foreground receiver. The existing
SX1262 standby rail convention is unchanged for compatibility with Pager.

The SX1262 profile selector is limited to the native 915 MHz band: 903–927 MHz
(integer presets plus 906.875 MHz), LoRa SF7–12, BW125/250/500 kHz, CR4/5,
private or public sync, and a fixed FSK/GFSK profile (4.8 kbps, 10 kHz deviation,
156.2 kHz receive bandwidth). Matching packet counts are not a spectrum
measurement, unique devices or validated identities. Unsupported modulation,
frequency, sync or packet formats may go undetected.

Analyze graphs per-interval observations and retains the dedicated Wi-Fi channel,
BLE activity and Wi-Fi packet waterfall views. Scanner retains detector flags
and reuses selected Wi-Fi and BLE audit signature hints (including custom BLE
rules); a match is only a possible identification. Additional offline-map
visualization of Wardriver logs and optional session exports for Analyze/Scanner
are separate future enhancements.
