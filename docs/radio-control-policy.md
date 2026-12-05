# Radio mode architecture

The configured mode and actual hardware state are separate concepts. The
three policies are On, On-Demand (default), and Off. In the final control
flow, On holds an idle power claim, On-Demand releases hardware when its
last consumer stops, and Off blocks new consumers and drains existing ones.
The status shown beside the selected mode must come from the hardware/driver,
not from the mode selection.

## First integration batch

RadioManager now defines a fixed-size policy for Wi-Fi, Bluetooth and the
SX1262. It defaults to On-Demand and gates Wi-Fi job and driver admission,
Bluetooth startup and managed scan/stack acquisition, and SX1262 operations.
Teardown is permitted in Off. The policy setter does not itself perform a
driver transition. Until manager-specific shutdown, persistence and UI
integration are complete, it is not exposed as a user-facing mode switch.

The tool catalog independently registers Meshtastic, LoRa Radio, and SX1262
Sub-GHz Radio. Existing mesh navigation is preserved; enabling mesh requires
the Meshtastic tool to be enabled. WiFi Networks / LAN and WiFi Network
Diagnostics are independently registered children of WiFi Audit. Their old
root placement labels are removed from the canonical layout.

## Remaining integration

- Persist mode preferences; restore at boot without bypassing boot recovery.
- Connect mode transitions to existing Bluetooth leases and Wi-Fi job/session
  ownership. Explicit Off must stop consumers, not merely release a manual
  claim. Preserve scarce-SRAM coexistence admission.
- Track the physical SX1262 rail independently of its modem owner; preserve
  exclusive ownership and release power on the final On-Demand lease.
- Main radio controls and Quick Controls must display mode and actual radio
  state separately; watch-face status reflects real activity.
- Verify shutdown, restart, job cancellation, power/sleep behavior, and
  simulator and device operation.
