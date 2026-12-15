# Radio mode architecture

The configured permission and actual hardware state are independent. Each of
WiFi, Bluetooth, the SX1262, GPS and NFC has three modes, persisted together in NVS
namespace `radio_modes`:

| Mode | Idle behavior | New consumers | Existing consumers |
| --- | --- | --- | --- |
| On | Hold an idle power claim | Allowed | Continue |
| Auto (default) | Release after the last consumer | Allowed | Continue |
| Off | Shut down hardware | Denied | Stop/cancel and drain |

The main radio pages use a mode selector and a separate driver/rail status.
Quick Controls cycles Auto → On → Off → Auto, with mode on the
left and actual ON/OFF on the right. Watch-face icons track actual power.
An explicit station connection is an ongoing WiFi claim until Disconnect;
passive discovery releases temporary radio power. On does not automatically
connect to a network or start a scanner, mesh or advertisement.

## Ownership and lifecycle

- RadioManager retains the existing admission lock, job/session ownership,
  driver wrapper and scarce internal-SRAM guard. RadioControl is a UI-task
  coordinator for preference persistence, existing consumer stop hooks and
  driver reconciliation. Mode selection persists the preference and returns
  without stopping or starting hardware in the click handler. Off closes
  admission immediately. It requests
  cancellation rather than deleting a worker or cutting its controller
  while it owns the driver. Bounded HTTP calls may take until their timeout
  to retire. Until then the last confirmed ON/OFF remains visible with a
  switching notice. WiFi/Bluetooth idle driver transitions run in one
  temporary 6 KiB background worker, released on completion. The UI owner
  still stops registered tools and owns GPS/NFC/SX1262 bus operations;
  SPI/PMU contention defers those changes. Repeated taps cannot interrupt
  an in-flight transition. Sleep waits for the driver worker to finish.
- WiFi and Bluetooth cannot run simultaneously in the current firmware.
  Selecting On for a blocked radio preserves the requested mode and shows
  actual OFF (unavailable). It gets an attempt when the conflicting owner
  releases. No forced eviction; startup failures are not retried every tick.
  A new explicit mode selection allows a retry. If both preferences are On
  after reboot, WiFi has deterministic first admission.
- Bluetooth On retains its existing manual idle claim. Auto releases
  only that claim; existing scan/stack users remain active. An exclusive
  peripheral may take an idle claim and the coordinator restores it
  afterward. Off initiates stop for registered consumers and drains managed
  leases. Exclusive drivers finish their existing asynchronous stop flow.
- SX1262 uses the actual ALDO3 PMU enable bit for status; all modem consumers
  acquire the rail before configuring it. Meshtastic has its own Start/Stop
  action. On powers the rail without starting Meshtastic; idle Auto
  turns it off. Modem ownership still prevents competing tools from
  reconfiguring one another. Generic, Pager and mesh releases restore idle
  power policy. No RF capabilities or modulation limits are expanded.
- GPS On retains its Manual lease during Smart Power suspension. A new tool
  request or full wake restores a suspended receiver. Motion Screen On alone
  leaves it suspended. GPS On shares the receiver with Car Finder, maps, track logging,
  Meshtastic position sharing, ADS-B, surveys and time sync. Auto releases
  only that idle lease; Off cancels active GPS ownership and position sharing,
  clears paused leases, and blocks new GPS requests including time sync.
- NFC On holds the idle rail claim without starting a read or emulation.
  With NFC power saving enabled, Smart Power temporarily releases this
  claim and blocks new sessions. Wake restores On, while Auto waits for a
  consumer. The persisted mode stays unchanged during suspension.
  Auto relinquishes that claim while preserving an active exclusive
  reader/writer/MIFARE/emulator owner. Off cancels sessions and drains any
  MIFARE worker before powering down; new requests are immediately refused.
  Neither GPS nor NFC competes for the WiFi/Bluetooth internal-SRAM allowance.
- The original three-byte NVS record is accepted unchanged; GPS and NFC are
  appended as Auto. All five modes persist on the next change. Auto retains
  the previous numeric value 0; the legacy Panel request spelling is still
  accepted, but the watch and Panel always display Auto.
- A cross-radio survey is one coordinated session. Off for any selected
  radio stops that session; an unrelated single-radio session is not stopped.
  Survey admission retains the original idle-radio prerequisite, so turn an
  idle On radio to Auto before starting a mixed survey.
- Boot loads configured preferences before optional auto-connect and add-on
  startup. Recovery suppresses automatic On claims until the next explicit
  selection. Power suspend prevents reconciliation; active powered rails
  block light sleep under the existing power lifecycle.

## Tool catalog

Meshtastic, LoRa Radio and SX1262 Sub-GHz Radio are separate registered tools.
WiFi Networks / LAN and WiFi Network Diagnostics are children of WiFi Audit
with independent tool policies. Core WiFi remains protected.

## Verification

Simulator integration tests cover mode persistence, boot recovery, idle power,
coexistence, active scans/leases, shutdown, SX1262 ownership, Quick Controls
and watch-face indicators. Existing firmware CI memory ceilings remain.
Physical testing is required for actual driver shutdown timing, PMU rail
readback, SRAM under load, repeated toggles, boot recovery and sleep.
