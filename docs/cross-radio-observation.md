# Cross-radio observation tools

Wardriver, Analyze and Scanner are independent top-level tools in the built-in
layout and Tools Manager. WiFi Audit retains AP, signature and security review;
BLE Audit retains advertisement/signature review and GATT tools.

All three observation tools have an explicit radio selector. Scanner and Analyze
are bounded to 60-second receive sessions; Wardriver offers 1, 15, 30 or 60 minutes. No scan starts on opening a tool. Wardriver requires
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
locking or turning the display off stops the foreground receiver by default.
Wardriver alone has an explicit Screen off: run option; GPS and selected radios
continue until Stop, duration expiry, storage removal, radio/GPS loss, or shutdown.
An ordinary exit stops the survey; opening Wardriver results does not. PIN lock
may return to the clock while the opted-in survey continues. Active surveys
prevent light sleep and consume more battery. The existing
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
rules); a match is only a possible identification.

## Wardriver moving analysis

Radar is no longer a separate tool or layout entry. Wardriver correlates repeated
Wi-Fi BSSIDs and BLE addresses (separately) with fresh receiver GPS fixes. It
retains detector classifications when available; ordinary devices are not
labelled trackers. Possible: ≥2 waypoints, ≥250 m, ≥5 min; Likely: ≥3 waypoints,
≥600 m, ≥10 min; Sustained: ≥4 waypoints, ≥1500 m, ≥18 min. GPS jitter below
120 m between counted waypoints is ignored. Results are bounded to 256 contacts
and ranked; the watch shows up to 16. These indicators are not proof of following:
passengers, own equipment, shared travel, large coverage areas, and address
randomization can cause false positives or missed observations.

Results / History shows the current/last survey and recent SD summaries.
Tap an indicator to stop the survey and center the offline map on its first
receiver position. Motion threshold transitions are local files under
/Wardrive/Motion_*.txt, and History.txt indexes completed sessions. Haptic
alerts are off by default; they can be enabled before starting. No mesh reports
are sent or used to escalate a contact. The unauthenticated Radar Phone Link
is disabled until a secure authenticated replacement is available.

LoRa/FSK observations remain packet activity, not individual device identities,
and are logged but never scored as co-movement. Full multi-point route overlays
and optional session exports for Analyze/Scanner remain future enhancements.
