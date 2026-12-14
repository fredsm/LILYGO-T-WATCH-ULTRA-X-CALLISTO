# Power Saving Mode

## Standard watch firmware and simulator

Build the watch as usual with `pio run -e twatch_ultra`. This path uses the
installed Arduino SDK. No Docker or custom SDK is required. The add-on build
inherits the same policy. The simulator models the standard policy.

Power Saving Mode in Settings defaults to Off. Tap its underlined name for
help. Its switch persists in internal NVS independently of the CPU setting.
Off keeps the CPU awake even after the display goes dark. Tap Power Saving Mode to expand its controls, or open Settings in Panel.
Choose 5, 15 (default), 30 or 60 minutes without input. The display
must be off. Automatic light sleep also waits for five seconds of blanking.
Allow light sleep, Reduce idle polling, Wi-Fi modem sleep and Bluetooth
idle polling default to enabled under the master switch. Bluetooth idle
polling requires Reduce idle polling. These switches control automatic
actions only. Disabling modem savings leaves the driver preference intact. Screen Off
Idle Timer set to Never disables automatic power saving. PIN timing is separate.

- Panel and USB SD take priority. Radio jobs and exclusive sessions also defer
  the policy. After they finish, existing idle time still counts.
- For an idle connected Wi-Fi station, preserve any existing modem sleep or
  request minimum modem sleep temporarily. The CPU stays awake. Quiet Wi-Fi,
  Bluetooth or motion polling can use a 20 ms UI loop delay instead of 5 ms.
  Driver traffic, storage operations and other blockers defer slower polling.
  An unrelated GPS lease can block CPU sleep while allowing idle Wi-Fi
  modem savings. Radio jobs, Panel and USB SD take precedence. The power
  manager restores only the modem setting it borrowed. Radio managers
  retain their normal leases and Auto / On / Off policy.
- GPS and LoRa keep their existing radio leases. Track Logger continues through
  screen blanking and automatic PIN lock with Power Saving Mode on. Reopen
  Track Logger and tap STOP to end recording. Leaving the logger normally,
  turning GPS off, or shutting down still stops it. No stationary-fix rule runs.
- Once blockers clear, use the existing explicit light sleep and wake paths.
  Motion Wake defaults to On. Motion restores a dimmed screen in place.
  From a blank display it opens the watch face, retaining the PIN lock.
  For light sleep the watch pauses the regular accelerometer stream and
  requests a supported BHI260AP motion event on GPIO8. It checks the sensor
  FIFO on wake so unrelated interrupts do not light the display. If the
  sensor cannot arm a wake event, the CPU stays awake to poll for motion.
  USB power, imminent deadlines, peripheral activity and bus
  ownership can also prevent sleep. Check Power Lifecycle in Diagnostics.
- For manual deep sleep, hold Power for three seconds and release, or scroll
  to Deep Sleep at the bottom of Settings. Tap Sleep and then Confirm within
  five seconds. Both show "Entering deep sleep..." for about one second before
  blanking the display and use the same shutdown sequence, even when Power
  Saving Mode is off. Hold Power or Back for three seconds to wake.

For a hardware check, unplug USB and test with motion sensing and all radios
off. Verify a light sleep and wake in Diagnostics after 16 idle minutes.
Repeat with Wi-Fi, Bluetooth, GPS logging and LoRa separately. Check network
continuity, track samples during lock and radio reception. Verify that Panel
uploads and USB SD transfers continue through the idle deadline. Compare
battery use under the same workload with the switch off and on.

## Scheduled wakes and diagnostics

Light sleep uses the earliest PIN, countdown, snooze or local alarm deadline.
The watch stays awake for the last second before a deadline, while ringing
or when a required clock sample is missing or stale. A daily alarm schedules
a silent clock check at most 15 minutes away to account for local time changes.
A stopwatch needs no periodic wake. Elapsed time includes light sleep.
PIN and clock checks leave the screen off. Alerts wake the display without
extending the PIN deadline. Unlock to access the alert controls. Manual
deep sleep has no alarm wake.

Diagnostics shows current consumers, the previous idle blockers, cumulative
blocked seconds by reason, the next deadline, last wake source, sleep totals
and the last eight battery samples. Samples are at least 15 minutes apart
and never wake the CPU. A plus sign marks charging. Concurrent blockers
overlap, so their durations should not be added. Panel reports its own
activity separately from the last non-Panel idle decision. History is in RAM.

## PM1 to PM4 watch checks

1. On battery, set the screen timer to one minute and the saving delay to five minutes.
   Turn radios off. Check that the screen blanks before sleep. Verify settings
   after restart and compare Panel with the watch. Close Panel before testing.
2. Run a stopwatch and a six-minute countdown. Confirm an alert at expiry,
   verify elapsed time, and check the wake source. Repeat with a paused timer.
3. Schedule an alarm, snooze it and test a shorter countdown. Verify both
   alerts. Test a PIN timeout before the alarm, then at the same time.
   PIN-only wake stays dark. Alerts never expose a protected tool.
4. Repeat with Wi-Fi and GPS logging together. Check that tracking continues,
   Panel and USB SD interrupt savings, and the selected CPU policy is retained.
   Compare battery use and wake counts under matched workloads.

## Motion Wake validation

Test with Power Saving Mode off first. Blank the display from a tool, wait
one second, then rotate the watch. Check the home screen with and without
a PIN lock. Confirm a dimmed tool stays open and turning Motion Wake off
prevents motion from lighting the display. Repeat on battery with Power
Saving Mode on and other sleep blockers cleared. Verify a light sleep and
wake in Diagnostics, then repeat with Power, Back and locked touch. Check
that movement during deep sleep does not wake the watch.

## Power management roadmap

PM1 through PM4 have firmware and simulator changes awaiting hardware validation.
The motion interrupt path predates this batch. Review PM5 through PM12 before
adding background scheduling or new peripheral suspension behavior.

| Phase | Scope |
| --- | --- |
| PM1 | Motion brightness, blank-screen wake and wrist detection |
| PM2 | Shared power policy, resource requirements and restoration |
| PM3 | Settings and detailed diagnostics |
| PM4 | Wake deadlines for alarms, timers and stopwatch |
| PM5 | Background scheduling and idle tools |
| PM6 | NFC suspension and restoration |
| PM7 | Wi-Fi modem power management |
| PM8 | Bluetooth connection-aware power saving |
| PM9 | GPS stationary detection and automatic restoration |
| PM10 | BHI260AP interrupt-driven wake and hardware tuning |
| PM11 | LoRa reception during light sleep |
| PM12 | Hardware validation, battery measurement and tuning |
