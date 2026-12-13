# LILYGO T-Watch Ultra × CALLISTO

**Custom firmware for the LilyGo T-Watch Ultra (ESP32-S3).** A smartwatch plus a full suite of RF, WiFi, BLE and NFC tools — reached from swipe gestures, the side buttons, and the on-screen **Tools** grid.

[![Development validation](https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/actions/workflows/validation.yml/badge.svg)](https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/actions/workflows/validation.yml)

⬇️ **[Download a current dev firmware artifact](https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/actions)** — select a successful dev build and flash its merged `.bin` at offset `0x0` (esptool or ESP Web Tools / esptool-js). Older upstream builds do not include CALLISTO's privacy changes.

---

## Developer handover

- [Repository development contracts (AGENTS.md)](AGENTS.md)
- [CALLISTO architecture and Phase 6 handover](docs/callisto-architecture.md)
- [Phase 6 hardware validation and performance worksheet](docs/phase6-validation.md)

Phase 6 core implementation through P6K passed the user-reported CI checkpoint on December 12, 2026. P6L documents the current architecture and validation procedure. Hardware acceptance and controlled before/after performance measurements remain outstanding.

---

## Previews

**Wardriver correlation (legacy screenshot)**

<img src="img/threat_radar.png" width="240" alt="Threat Radar">

**Watch face & system**

| Clock | Time | Settings | Settings |
| :---: | :---: | :---: | :---: |
| ![Clock](img/Clock.bmp) | ![Time](img/Time.bmp) | ![Settings](img/Settings1.bmp) | ![Settings](img/Settings2.bmp) |

**Radios**

| WiFi | Bluetooth | LoRa | GPS | NFC |
| :---: | :---: | :---: | :---: | :---: |
| ![WiFi](img/WiFi_Radio.bmp) | ![Bluetooth](img/Bluetooth_Radio.bmp) | ![LoRa](img/LORA_Radio.bmp) | ![GPS](img/GPS_Radio.bmp) | ![NFC](img/NFC_Radio.bmp) |

**Tools grid**

| Tools | Tools | Tools | Tools |
| :---: | :---: | :---: | :---: |
| ![Tools](img/Tools1.bmp) | ![Tools](img/Tools2.bmp) | ![Tools](img/Tools3.bmp) | ![Tools](img/Tools4.bmp) |

**Meshtastic & wardriving**

| Messages | Nodes | Send | Map |
| :---: | :---: | :---: | :---: |
| ![Messages](img/Meshtastic_Messages.bmp) | ![Nodes](img/Meshtastic_Nodes.bmp) | ![Send](img/Meshtastic_Send.bmp) | ![Map](img/Meshtastic_Map.bmp) |

| Configuration | Configuration | Wardriver |
| :---: | :---: | :---: |
| ![Configuration](img/Meshtastic_configuration1.bmp) | ![Configuration](img/Meshtastic_Configuration2.bmp) | ![Wardriver](img/Wardriver.bmp) |

---

## Features

**Smartwatch**
- Clock — analog / digital face, battery, live LoRa · BT · WiFi · SD · NFC status, detector badges
- Settings — brightness, faces, 12/24h, dim, haptics, motion-wake, manual time
- TIME hub — Alarm · Stopwatch · Timer · Calendar
- Screenshot — long-press capture to SD

**Meshtastic & LoRa**
- Meshtastic — RX/decrypt, messages, DMs, per-packet RSSI/SNR/hops
- Nodes — heard-node list, traceroute, position request
- Send Message — presets, compose, DM with ACK
- Map — local SD tiles, peer nodes, and direct GPS destination guidance ([map setup](docs/gps-architecture.md#prepare-sd-map-storage))
- Mesh radio status · LoRa Radio · ESP-NOW

**Navigation & Radios**

- [Internet Access policy and Network Activity Log](docs/network-access-policy.md): Internet Off by default; local networking remains available.
- GPS — fix, satellites, offline location
- Date & Time — offline RTC/GPS/manual or opt-in NTP, independent regional timezone rules ([guide](docs/date-time.md))
- Per-radio status screens — WiFi · Bluetooth · SX1262 · GPS · NFC; All five share persisted [three-state modes](docs/radio-control-policy.md) with Quick Controls, separate from actual hardware status

**NFC**
- Read (ISO 14443 / 15693) · Write NDEF (text / URL / phone)
- NFC (Reader / Writer, MIFARE Audit, Saved Cards, Emulator profile workflow; RF listen support pending)

**WiFi tools**
- WiFi core power/scan/connect and independent Internet Access switch · WiFi Audit (LAN discovery, network diagnostics, Network Activity Log and grouped security tools)
- Scanner (unified, explicit 60-second sessions; Stop, leave screen or screen-off ends the session)
- Wardriver (WiGLE CSV + GPS) · Evil Twin detector
- Deauth · ARP MitM · Panel (web) · Auto

**BLE tools**
- Flipper detector · Find My and BLE serial-module detection via shared classifiers
- BLE Audit (built-in/custom signatures, GATT Explorer, Drone ID, advertisement inspector) · BLE Spoof (controlled test advertisements)
- Mouse (BLE HID)

**Sub-GHz / RF**
- Pager (POCSAG / FLEX) · SX1262 Sub-GHz Radio · Meshtastic · LoRa Radio
- Waterfall · Analyze (WiFi/BT spectrum) · GPS (Car Finder, Maps, Waypoints, Track Logger)

**Wardriver — prolonged moving analysis**
- Select Wi-Fi, BLE, LoRa and/or FSK reception; run a bounded 1/15/30/60-minute survey. Local GPS-correlated Wi-Fi/BLE co-movement indicators (Possible → Likely → Sustained), offline receiver-location map, SD history, and opt-in haptics/screen-off continuation. Indicators are not proof of following; no automatic mesh reporting.

**System & misc**
- Task Manager · Layout Manager · SD Manager (includes USB mass storage)
- Firmware flashing: Settings > USB Bootloader (confirmation required). Wait for the ESP32-S3 ROM USB Serial/JTAG port to appear; select that port in PlatformIO if it differs from the normal watch CDC/MSC port.
- Mic Rec · Assist · API Tools (T-Dongle-C5, ADS-B) · Cameras

---

## Onboarding privacy (dev)

The first-use authorized-use disclaimer is entirely local. Only an acceptance
flag is stored in NVS. Email collection, install identifiers, install pings and
the corresponding backend have been removed. On boot, firmware deletes legacy
onboarding email, ID and ping-status keys without resetting existing acceptance,
PIN or other settings. This is logical NVS deletion, not a forensic flash wipe.
The legacy bundled web-flasher binary has been retired; use a current build from
[CALLISTO's dev branch](https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO/tree/dev).

## Web Panel (dev)
To start Panel, configure the watch PIN and create a **Credential** in Vault with reference
`panel-auth-login`, your chosen username and a password of at least eight characters.
Grant **Panel** access to that record. Vault must be unlocked or in Permitted Lock
with the grant; Full Lock refuses startup. Start AP or LAN from the watch, approve its PIN
challenge and verify the displayed HTTPS certificate fingerprint in the browser.
Sign in with the Vault username/password and the displayed six-digit pairing code.
The browser receives an independent high-entropy session credential; the pairing code
cannot directly access the API. Stop/restart Panel after changing the credential.

Ordinary SD files can be managed remotely. Reading an individual Vault secret or editing
`/Settings/settings.txt` additionally requires physical watch PIN approval. The settings
file is validated before replacement; use the Settings page for live changes.
Private Vault/key databases, raw credentials and protected-path deletion remain local-only.

## Credits & License

Fork of **[r3dfish/13-37](https://github.com/r3dfish/13-37)** — MIT. See [LICENSE](LICENSE) and third-party notices in-tree.

Technique ports (MIT):
- **[C5Lab/projectZero](https://github.com/C5Lab/projectZero)** — WPA3 SAE Overflow attack (mbedTLS P-256 SAE Commit flood with per-frame spoofed MAC) and the D-UCB channel-selection bandit used by the wardriver.
- **[nfc-tools/mfcuk](https://github.com/nfc-tools/mfcuk)** — reader-side Crypto-1 (`crapto1`) used by the Mifare dictionary attack (GPLv2, vendored in `src/crapto1.{c,h}`).

**Responsible use:** the RF / WiFi / BLE tools are for education and authorized security testing on hardware and networks you own or have permission to test. You are responsible for complying with local regulations.


## Unified NFC and reader manager

The **NFC** folder contains Reader / Writer (Card Info, NDEF and Memory), MIFARE Audit, Saved Cards and Emulator. See [NFC architecture](docs/nfc-architecture.md) for local NDEF profiles, the read-only emulator and the current driver limitation.
The NFC radio status screen provides the same controls; the power switch keeps
the reader rail enabled when desired. A one-shot operation can temporarily power
the rail and restores its previous off state when finished. No scans run in the
background unless an app explicitly requests a read. All NFC operations share
one exclusive reader lease; a write or MIFARE audit cannot be interrupted by an
automation. Task Manager and disabling NFC in Tools Manager stop active sessions.

Memory supports freely readable NFC-A Type 2 user data only (capability container
validated, complete reads required). BEFORE/AFTER snapshots remain in RAM until
explicitly saved; comparison refuses a different UID or memory size. Select View
BEFORE or View AFTER to choose the slot, then Save to SD. Saved Captures previews
the two text files (also accessible in SD Manager). Use these tools on tags you
own or are authorized to test. NDEF writes require an already formatted tag;
there is no implicit format. NDEF reads report text and URI content; other
record types are identified without exposing credential payloads. URLs and tag
contents are never executed automatically.

### Native automation API

Built-in apps can include `src/nfc_reader_manager.h` and call from the main
application task (not from a FreeRTOS worker or ISR):

```cpp
// Start only after the user's explicit action; retain the ID in app state.
NfcRequest scan = nfc_reader_request(NfcReadMode::Ndef, 10000);
// 0 = busy or disabled; do not retry continuously.

// In the app's periodic tick (the firmware already pumps nfc_reader_tick):
NfcReadResult tag;
if (scan && nfc_reader_take(scan, tag)) {
    scan = 0;
    if (tag.status == NfcReadStatus::Ok &&
        tag.payload_kind == NfcPayloadKind::Text && tag.payload_complete) {
        // Match tag.payload + tag.payload_length to a local allowlist.
        // Run only a user-configured, authorized action.
    }
}
// On app exit, cancel an outstanding ID and consume its terminal result.
```

`CardInfo` gives UID, SAK and ATQA; `Ndef` also returns the exact bytes
of the first supported text/URI record (when complete); `Type2Memory` returns
bounded data from page 4. Request timeouts are 1–30 seconds. Results are
single-consumer and expire after 30 seconds. Tags are untrusted input; a UID is
not proof of identity. There is no external network traffic in the NFC manager.
The JSON/Lua add-on SDK does not expose NFC yet; it will need a separate
permission-checked service before third-party add-ons can request reads.
