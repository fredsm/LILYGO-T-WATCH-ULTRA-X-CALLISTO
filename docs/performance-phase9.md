# Phase 9 — Peripheral power and sleep/resume lifecycle

## 9A — Power states and ownership

The UI owns the power lifecycle. Screen off, light sleep and deep sleep
are different states. Screen off pauses refresh, finishes outstanding QSPI
DMA, sleeps the panel, and gates the display rail. Wake reverses that
sequence and only enables LVGL input when panel/brightness restoration
has completed. I2C errors or quarantined DMA defer the transition.

Settings exposes independent idle timers:
- Screen Off Idle Timer: 60 s (default), 300 s, Never.
- Auto Lock Idle Timer: 300 s (default), 3600 s, Never.

Both run from the latest touch or physical button activity; either may be
disabled without disabling the other. Preferences are stored in internal
NVS and mirrored to SD settings. The former 3000-second screen-off setting
migrates to 300 seconds. PIN lock is independent of temporary sleep input
lock. A lock deadline during light sleep schedules an RTC timer wake without
lighting the panel.

Settings also offers confirmed Restart Watch and USB Bootloader actions via
the same managed stop/drain path as power-off.

## 9B — Retentive light sleep

With [Smart Power Save Mode](power-save.md) enabled, after the configured delay (15 minutes by default) without input and at least five seconds with the screen off, the power manager may use
ESP light sleep. It does not use LilyGo's destructive lightSleep helper,
which unmounts SD and unconditionally enables peripheral rails on wake.
The existing SPI, UART, I2C, SD, application state and radio preferences
are retained. No peripheral is restarted merely because the CPU wakes.

Idle eligibility is intentionally conservative: active radio controllers
or jobs, audio, GPS, LoRa, NFC, onboarding, pending storage, USB SD or data-host/attach grace (not charging alone),
alerts, imminent or unsafe deadlines, unavailable motion interrupts with Motion Wake enabled, QSPI, I2C, SPI or a pending PMU
IRQ veto sleep. When blocked, normal screen-off behavior continues;
eligibility is rechecked every 500 ms. Motion Wake can use the BHI260AP interrupt for light sleep. Saved WiFi auto-connect may prevent entry. Screen Off set to Never disables only the display timer. Power Saving still blanks the display at its configured idle deadline when enabled.

Before sleep, audio/radio/storage admission is closed and a nonblocking
SPI lifecycle reservation is acquired. Diagnostics and the CPU sampling
governor pause. The light sleep wake sources are Power, Back, touch with or without PIN lock, enabled sensor events and the earliest PIN, alarm, snooze, countdown or clock-check deadline. A key press wakes and turns on the screen, whereas other PMU interrupts, PIN deadlines and clock checks can wake the CPU without turning on the screen. A failed
sleep attempt restores ownership/admission as on wake. The normal CPU
preference remains unchanged; Auto restarts with a fresh sample window.

## 9C — Staged deep sleep

The current power-off gesture is a three-second hold followed by release
(to avoid immediately waking on a still-held power key). It immediately
locks input and turns off the screen, then advances the following stages:

1. **Stopping workers:** stop admitting new managed audio/radio work,
   request GPS, audio/voice, ADS-B and NFC worker shutdown, and stop
   USB media exposure. Wait for worker/transaction acknowledgment.
2. **Final storage:** allow the existing final storage submission, wait
   for accepted work, release cached image leases, and close admission.
3. **Draining:** wait for storage leases, QSPI completion, I2C and SPI.
4. **Drivers:** reserve radio/SPI lifecycle access; verify WiFi and BLE
   controllers are actually stopped and recheck ownership. Arm PMU
   Power and Back wake and hand off to the vendor full peripheral shutdown.
5. **Deep sleep:** vendor shuts down the display, SD, remaining peripheral
   rails and buses. Power and Back are armed for wake. A short wake press
   is rejected by the existing early boot gate; a three-second hold boots
   normally and restores saved settings/PIN state.

Stages advance on successive UI ticks, not an unbounded spin waiting
for a worker. There is deliberately no force-after-timeout fallback
that tears down a driver beneath a live owner. A stuck native driver,
uncooperative worker or unrecoverable bus failure can delay shutdown;
the screen remains off. Some vendor/SDK calls remain synchronous
(including USB stop and final deep sleep rail settling). This is not yet
a guarantee of bounded native shutdown latency or measured current.

## 9D — Boot and diagnostics

Boot turns off the probed GPS UART/rail and speaker amplifier to match
the initial UI state; later owners enable them when needed. Existing
NFC-off boot behavior is retained. System Diagnostics reports current
power stage, idle veto mask, light sleep entry/wake/abort counts, last
sleep duration, and last shutdown drain duration and observed veto mask
(retained across intentional deep-sleep reboot). Duration measures
software drain, not the vendor's final rail-settling time.

## 9E — Verification

Desktop simulator uses the same state machine and admission gates,
mock power button, screen state and deep wake gate. Native-only PMU,
bus-health, motion and physical-driver details are not modeled.
Regression tests cover deadline veto, deferred shutdown, storage
admission restoration, exclusive SPI reservation, stage order and
millisecond counter wraparound. The LilyGo patch must be idempotent.

Watch acceptance (pending):
- Confirm screen off at 60 seconds, brief power-key wake, and retained
  PIN lock. Test screen timer Never and 300 seconds, plus independent auto-lock.
- Disable motion wake and disconnect/disable radios and active services;
  enable Smart Power Save Mode, wait for 15 idle minutes and confirm light sleep and short key wake,
  repeated cycles, brightness, touch and SD/GPS state.
- Verify screen-off-only operation while GPS, radio, chime, timer,
  alarm/snooze or USB is active. Repeat with Motion Wake enabled to check wrist wake.
- Power off during storage and audio work; confirm drained data and safe
  device shutdown. Verify touch and charging cannot wake deep sleep, short Power/Back taps are rejected, and a three-second hold of either button boots normally.
- Review Diagnostics and measure actual screen-off, light-sleep and
  deep-sleep current, wake latency, and native shutdown timing.

Phase 10: CPU governor tuning and final performance verification.
