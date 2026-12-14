# Power Saving Mode

## Standard watch firmware and simulator

Build the watch as usual with `pio run -e twatch_ultra`. This path uses the
installed Arduino SDK. No Docker or custom SDK is required. The add-on build
inherits the same policy. The simulator models the standard policy.

Power Saving Mode in Settings defaults to Off. Tap its underlined name for
help. Its switch persists in internal NVS independently of the CPU setting.
Off keeps the CPU awake even after the display goes dark. On starts evaluating
power saving after 15 minutes without input, with the display off. Screen Off
Idle Timer set to Never disables automatic power saving. PIN timing is separate.

- Panel and USB SD take priority. Radio jobs and exclusive sessions also defer
  the policy. After they finish, existing idle time still counts.
- For an idle connected Wi-Fi station, preserve any existing modem sleep or
  request minimum modem sleep temporarily. The CPU stays awake. Quiet Wi-Fi,
  Bluetooth or motion polling can use a 20 ms UI loop delay instead of 5 ms.
  Driver traffic, storage operations and other blockers can defer this change.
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
  USB power, timers, peripheral activity and bus
  ownership can also prevent sleep. Check Power Lifecycle in Diagnostics.
- Hold Power for three seconds and release for manual deep sleep. Hold Power
  or Back for three seconds to wake.

For a hardware check, unplug USB and test with motion sensing and all radios
off. Verify a light sleep and wake in Diagnostics after 16 idle minutes.
Repeat with Wi-Fi, Bluetooth, GPS logging and LoRa separately. Check network
continuity, track samples during lock and radio reception. Verify that Panel
uploads and USB SD transfers continue through the idle deadline. Compare
battery use under the same workload with the switch off and on.

## Motion Wake validation

Test with Power Saving Mode off first. Blank the display from a tool, wait
one second, then rotate the watch. Check the home screen with and without
a PIN lock. Confirm a dimmed tool stays open and turning Motion Wake off
prevents motion from lighting the display. Repeat on battery with Power
Saving Mode on and other sleep blockers cleared. Verify a light sleep and
wake in Diagnostics, then repeat with Power, Back and locked touch. Check
that movement during deep sleep does not wake the watch.

## Power management roadmap for discussion

The Motion Wake fix covers part of PM1 and the wake path in PM10. Further
work and hardware tuning remain subject to review.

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
