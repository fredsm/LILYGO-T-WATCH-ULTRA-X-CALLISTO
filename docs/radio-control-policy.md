# Radio mode architecture

The configured permission and actual hardware state are independent. Each of
WiFi, Bluetooth and the SX1262 has three modes, persisted together in NVS
namespace `radio_modes`:

| Mode | Idle behavior | New consumers | Existing consumers |
| --- | --- | --- | --- |
| On | Hold an idle power claim | Allowed | Continue |
| On-Demand (default) | Release after the last consumer | Allowed | Continue |
| Off | Shut down hardware | Denied | Stop/cancel and drain |

The main radio pages use a mode selector and a separate driver/rail status.
Quick Controls cycles On-Demand → On → Off → On-Demand, with mode on the
left and actual ON/OFF on the right. Watch-face icons track actual power.
An explicit station connection is an ongoing WiFi claim until Disconnect;
passive discovery releases temporary radio power. On does not automatically
connect to a network or start a scanner, mesh or advertisement.

## Ownership and lifecycle

- RadioManager retains the existing admission lock, job/session ownership,
  driver wrapper and scarce internal-SRAM guard. RadioControl is a UI-task
  coordinator for preference persistence, existing consumer stop hooks and
  driver reconciliation. Off closes admission immediately. It requests
  cancellation rather than deleting a worker or cutting its controller
  while it owns the driver. Bounded HTTP calls may take until their timeout
  to retire. Until then status remains ON (stopping).
- WiFi and Bluetooth cannot run simultaneously in the current firmware.
  Selecting On for a blocked radio preserves the requested mode and shows
  actual OFF (unavailable). It gets an attempt when the conflicting owner
  releases. No forced eviction; startup failures are not retried every tick.
  A new explicit mode selection allows a retry. If both preferences are On
  after reboot, WiFi has deterministic first admission.
- Bluetooth On retains its existing manual idle claim. On-Demand releases
  only that claim; existing scan/stack users remain active. An exclusive
  peripheral may take an idle claim and the coordinator restores it
  afterward. Off initiates stop for registered consumers and drains managed
  leases. Exclusive drivers finish their existing asynchronous stop flow.
- SX1262 uses the actual ALDO3 PMU enable bit for status; all modem consumers
  acquire the rail before configuring it. Meshtastic has its own Start/Stop
  action. On powers the rail without starting Meshtastic; idle On-Demand
  turns it off. Modem ownership still prevents competing tools from
  reconfiguring one another. Generic, Pager and mesh releases restore idle
  power policy. No RF capabilities or modulation limits are expanded.
- A cross-radio survey is one coordinated session. Off for any selected
  radio stops that session; an unrelated single-radio session is not stopped.
  Survey admission retains the original idle-radio prerequisite, so turn an
  idle On radio to On-Demand before starting a mixed survey.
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
