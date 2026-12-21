# BLE architecture

## Stage 1A–1C: NimBLE host checkpoint

The existing `twatch_ultra` environment now pins NimBLE-Arduino 2.5.1.
The rollback reference is `baseline/bluedriod-cutoff`; there is no dual-host
or alternate Bluetooth build environment. `ble_nimble_host.cpp` owns the
ESP32 controller/VHCI and native NimBLE host lifecycle. Startup requires
host synchronization, and shutdown waits for the host stop acknowledgement
and event-loop exit before freeing resources. A timeout retains controller
ownership; it does not force deinitialization. NVS initialization errors
fail closed without erasing settings. The 40 KiB contiguous internal heap
guard, boot-risk breadcrumbs, radio transition lock, and Wi-Fi/BLE exclusion
remain in force.

The Bluetooth manager shares one passive scan among up to four consumers
(50 ms scan interval, 30 ms window, duplicate filtering disabled). Each
legacy HCI advertisement is copied into a 64-report PSRAM queue; the UI
drains up to 16 reports per pass. The neutral record preserves RSSI, event
type, address type, canonical address byte order and up to 31 raw bytes.
Overflow is counted, never blocked. Registration changes invalidate queued
reports; observations older than one second are discarded and counted instead
of being associated with a new location or creating delayed alerts. The last
scanner closes its queue; manual ON and non-scanning
leases do not require a queue. The `esp_ble_gap_cb_param_t` compatibility
adapter is data-only and does not invoke the old GAP host. Extended reports
and active scanning are outside this checkpoint.

Available for hardware verification: Bluetooth status/ON/Auto/OFF, passive
observations by BLE Audit, Analyze, Scanner, Wardriver, signatures/monitor,
Drone ID, and the GATT Explorer device list. The existing Bluedroid
connection/advertising implementations are fenced off: GATT enumeration,
tracker ring, Mouse, Test Advertisements and RID Spoof are unavailable until
individually migrated. The old unauthenticated Phone Link remains disabled.
The PM8 connection-interval policy is retained as a simulator fixture, but
its Bluedroid transport calls are not enabled on firmware.

Next milestones, in order:

1. Finish Stage 1 tool migrations and retire the remaining legacy adapter
   code; verify NimBLE on the watch.
2. Stage 2: lightweight GATT discovery, capability negotiation, secure
   connections, fallback transport.
3. Stage 3: L2CAP CoC primary bidirectional, credit-controlled transport.
4. Stage 4: BLE Smart Link Manager, trusted phone sessions and reconnection.
5. Stage 5: Connectivity Manager, with Wi-Fi/BLE gateway selection and
   request management. Smart Power governs connection parameters and energy
   across the layers.

### Checkpoint validation

Run the existing firmware and simulator CI builds. The new
`ble_nimble_host_manager` test exercises the actual shared lease/queue
manager against a simulated host, including startup/scan/stop failures,
allocation failure, bounded dispatch, queue overflow, membership changes,
Wi-Fi admission, and independent owner release. The test cannot validate
actual VHCI, HCI timing, or controller RAM consumption.

On the baseline branch and again on this checkpoint, record firmware image
size, free and largest **internal** heap before BLE, with manual ON but no
scan, with one scanner, and after the final release. The new host logs
`[BLE NimBLE]` before start, host ready, failed startup and stopped snapshots.
Record stop-to-idle time and repeat at least ten power cycles, also test
manual ON + shared scan, switching to Auto, Off during a scan, with a Wi-Fi
connection owned, and after background Smart Power entry. Allow the FreeRTOS
idle task to reclaim the exited host stack before measuring final heap.
Check the UI stays responsive, no owner or controller remains stuck, and
known advertisement data appears unchanged. Verify the linked firmware map
contains no live Bluedroid host entry points before declaring removal final.
No on-device memory numbers are claimed until measured.

## Original tool design and migration reference

The following sections describe the existing individual tool contracts.
Where they mention Bluedroid callbacks or active GATT/HID/advertising,
those are the migration targets rather than active checkpoint functionality.

The core **Bluetooth** tool opens the existing radio-status screen (also used
by the Power/swipe navigation). It is a protected system control, separate from
BLE Audit, BLE Spoof and Mouse. Quick Controls and the screen share the manual
power claim in `bluetooth_manager.h/.cpp` (renamed from the BLE Scan Manager).
Manual ON initializes the controller/host without registering a scanner.
Manual OFF releases that claim; a running tool may keep Bluetooth active,
and the screen reports that status. The last owner releases the controller.
Exclusive HID/advertiser admission continues to reject other active owners.
Task Manager can stop the manual claim as well as the individual tools.

Existing scan, stack and advertising APIs retain their names and ownership
semantics; Bluetooth Manager is the common hardware access layer. Full GATT
connection/owner centralization is a separate future revision.

BLE Audit uses the shared passive scanner and its existing privacy/pairing heuristics. Nearby advertisements enter a bounded queue and the signature engine evaluates raw advertising fields on the UI task before the discovery table can discard hits.

## Power policy and future mobile data

Smart Power Save observes scanner count, shared stack holds and exclusive
ownership. Mouse owns its GAP callback. It publishes completion events for
the UI to process and keeps pairing and connected reports at full priority.
See [PM8 behavior and hardware checks](power-save.md#pm8-bluetooth-power-saving).

The legacy Phone Link remains disabled. A BLE connection alone does not
authorize Internet access. The PM8A/B adapter in ble_link_power.h is for a
future authenticated data peripheral. It does not pair, authenticate, acquire
a radio, send payloads or expose a new service.

1. On the UI task, after authentication with a live connection and one
   shared stack lease, call ble_link_attach(peer). Keep the returned nonzero
   session token. Other GATT users remain protected by default.
2. Use ble_link_activity(token, traffic) for Routine, Transfer or Idle.
   Report Transfer before a burst, retain it through backpressure and report
   Idle only when queues drain. Saving requires five idle seconds and an
   eligible Smart Power decision. The transport must tolerate the old timing
   while negotiation is pending or refused.
3. Detach with ble_link_detach(token) on disconnect or authorization loss,
   before releasing the lease. A new token rejects stale activity and detach
   calls. Final stack release invalidates the lease generation.
4. The shared GAP callback publishes a single matching peer completion.
   UI code checks the actual interval and latency. Only one request can be
   outstanding. Wait up to eight seconds, then retry after five and thirty
   seconds, at most three attempts per target. A changed target resets the
   retry budget. No rejection triggers controller teardown. The peer address
   is kept only in RAM and excluded from diagnostics.

## BLE Audit: signatures and monitoring

* Open Signatures / Monitor, add rules, select individual rules or ALL/NONE, and tap MONITOR. A named discovery can prefill a rule using Save as signature.
* Rules combine a name match (exact/prefix/contains), optional AD-field prefix with hex bytes and whole-byte wildcards (??), and minimum RSSI. Fields are ANDed. Manufacturer/service IDs are represented by the leading bytes of their AD data in on-air byte order. A signature match is not a device identity or proof of a security issue.
* Up to 16 rules persist locally in NVS. Alerts use a 30-second per-rule cooldown and a 20-entry bounded history. Monitoring is opt-in and remains active until stopped, disabled in Tools Manager or killed in Task Manager. No GPS, device addresses, or cloud logging in the history.
* Settings includes a vibration toggle (on by default) and Keep last 20 alerts (off by default). When enabled, history is saved to NVS no more often than every 30 seconds during monitoring, and flushed when explicitly stopped. A sudden loss of power can lose the most recent unsaved matches. The history screen shows UTC when the watch clock is valid, otherwise uptime and whether the record came from a previous session. Turning off retention deletes the saved snapshot; CLEAR HISTORY also clears the in-memory list after confirmation.
* Signatures > Settings > IMPORT/EXPORT operates on `/BLE/signatures.json` on SD. Export writes a temporary file before replacing the previous file; import validates the entire file before replacing NVS rules. Both actions require a second tap; import requires monitoring stopped. If SD is unavailable or owned by USB, the action is rejected. An interrupted export may leave `signatures.bak` or `signatures.tmp` for manual recovery. Export a copy before importing to preserve existing rules.

### Built-in signature library

Signatures / Monitor > BUILT-IN exposes five opt-in groups, stored separately from up to 16 custom signatures. ALL/NONE affect the displayed library (built-in or custom). Selection persists after reboot; monitoring itself does not auto-start.

* Apple Find My: existing Apple manufacturer, subtype and record-length check.
* Meta devices: the six original identifiers and five exclusion identifiers.
* BLE serial modules: all 33 original name prefixes and both serial service UUIDs. A match does **not** establish that the device is a skimmer.
* Drone Remote ID: existing BLE service-data recognition (legacy BLE only), with the Basic ID decoder retained under BLE Audit > Drone ID.
* HID devices: existing HID service/solicitation identification.

Direct, fixed classifiers preserve original detection logic. No general OR/NOT expression language or changes to the custom signature schema are introduced. Scanner/Wardriver reuse the same pure Find My/serial classifiers; their explicit scan logging and Wardriver-only moving analysis remain separate from opt-in BLE Audit alert history. Group alerts use the same 30-second group cooldown.

The live scan labels matched groups, and Inspect advert shows a snapshot of the last raw advertisement. An explicit Save raw snapshot queues a local SD append to `/BLE/advertisements.txt`; nothing is saved automatically by this inspector. The snapshot can contain identifiers encoded by the broadcasting device. GATT Explorer is nested under BLE Audit; stop signature monitoring before opening it. Only connect to devices you own or are authorized to test. The old standalone Meta/Skimmers screens and Phantom advertiser are removed, as are the separate AirTag, Drone ID and GATT top-level tiles. No layout-name compatibility aliases are added.

### Portable signature schema (version 1)

```json
{
  "version": 1,
  "signatures": [
    {
      "label": "Lab beacon",
      "name": "TW-TEST",
      "name_match": "prefix",
      "min_rssi": -90,
      "ad_type": 0,
      "pattern": "",
      "enabled": 1
    }
  ]
}
```

Files are limited to 8192 bytes and 16 records. All fields are required; unknown or duplicate fields, invalid/truncated JSON, and invalid rules are rejected. `enabled` is 0 or 1, `name_match` is exact/prefix/contains, minimum RSSI is -120..0, and label/name are up to 24 printable ASCII characters (no pipe character). `ad_type` is decimal: 0 (no AD constraint), 255 (manufacturer), 22/33/32 (service data 16/128/32), 2/3/6/7 (UUID lists). Patterns are up to 16 bytes, space-separated hex or whole-byte wildcards. A constrained AD field requires at least one fixed byte. Empty rule lists are allowed and replace all existing rules.

## BLE Spoof: controlled lab tests

BLE Spoof replaces the standalone RID Spoof tile. The existing RID screen is nested, not enhanced; use it only for isolated authorized receiver tests.

The lab beacon is non-connectable, with exclusive advertising ownership so it cannot take over phone-link or active scanners. TEST PROFILES provides four independently saved local slots. Each has an optional 12-character alphanumeric/underscore/hyphen suffix (the advertised name always starts with TW-TEST), a 5/10/30-second limit, and a 500/1000/2000 ms interval. Save & Select makes the chosen slot active for this session. Transmission requires an explicit START TEST and stops on timeout, screen exit, tool disable, task-manager stop or shutdown. No custom MAC, arbitrary raw payload, manufacturer impersonation or flood mode is added.

Optional audio notifications remain a follow-up; they must coexist with the alarm/timer speaker owner without interrupting it.

## Hardware validation

Verify passive matches on known test advertisements, rule selections after reboot, cooldown, import/export with USB ownership, opt-in history restoration/clear, and exclusive test beacon start/stop with a second receiver. Verify behavior on the physical watch before relying on alerts.
