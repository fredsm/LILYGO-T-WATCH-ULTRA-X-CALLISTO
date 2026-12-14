# Power Saving Mode

## Standard watch firmware and simulator

Build the watch as usual with `pio run -e twatch_ultra`. This path uses the
installed Arduino SDK. No Docker or custom SDK is required. The add-on build
inherits the same policy. The simulator models the standard policy.

Power Saving Mode in Settings defaults to Off. Tap its underlined name for
help. Its switch persists in internal NVS independently of the CPU setting.
Off keeps the CPU awake even after the display goes dark. Tap Power Saving Mode to expand its controls, or open Settings in Panel.
Choose 5, 15 (default), 30 or 60 minutes without input. The earlier of the
screen timer and the power saving delay blanks the display. Even with Screen
Off set to Never, the saving deadline blanks the screen. The stored timer
stays unchanged. Turning off Power Saving restores Never. PIN timing and CPU
frequency settings remain independent.

The watch reports Awake, Power Saving or Deep Sleep. A blank display can
still mean Awake. During Power Saving the CPU can sleep automatically once
the display has been off for five seconds and all blockers have cleared.
Diagnostics counts total Power Saving time including time in CPU sleep,
and reports CPU sleep time separately. The former Allow light sleep
preference is ignored.

Reduce idle polling, Wi-Fi modem sleep and Bluetooth idle polling default
to enabled under the master switch. Bluetooth idle polling requires Reduce
idle polling. Disabling modem savings leaves the driver preference intact.

- Panel and USB SD pause power saving while the display timers continue.
  AP keeps its radio session. LAN requests full Wi-Fi performance from
  startup through idle pauses, even with the display on. Closing Panel
  restores the previous station setting and allows idle savings again.
  Jobs can borrow full performance. When work ends, existing idle time counts.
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

## Radio power interface and PM7 Wi-Fi

The UI reads radio_power_status for each RadioKind. Configured mode, actual
power, current consumers, supported actions, last wake and policy counters
are separate. A manager that does not support a transition rejects it.
Only Wi-Fi implements reduction and restoration in PM7. Existing jobs and
sessions keep their normal admission and cleanup. No new background task,
credential store or SDK is required.

- A connected, idle station can use minimum modem sleep. An existing maximum
  modem sleep setting is preserved. The CPU remains awake. Turning off the
  modem option restores the previous driver policy and disables PM7 retries
  and idle release.
- When a job or session claims a reduced station, admission requests full
  performance before returning to the caller. This happens under the radio
  transition lock outside the metadata critical section. A failed power
  hint is recorded and does not cancel the job. The next eligible idle
  evaluation returns to modem savings, normally within 500 ms.
- LAN Panel shares the connected station. Panel, exclusive sessions and
  USB SD prevent idle reduction. AP mode is never treated as a station.
  Wake restores the driver preference. Stopping the driver discards the
  borrowed setting so it cannot affect the next driver instance.
- For a previously connected station with both Auto-connect and SDK
  reconnect enabled, PM7 replaces automatic retries during idle with
  attempts after 15, 30, 60, 120, 240 and then 300 seconds between attempts.
  It uses only the existing station configuration. Wi-Fi Off, a disabled
  tool, disabled Auto-connect or locked Vault prevent idle retries.
- A disconnected Auto station without Auto-connect may be released after
  30 additional idle seconds. The lifecycle worker rechecks the connection
  and radio ownership before stopping the driver. On retains power. No
  mode is changed, and a connected station is never released for inactivity.

Watch and Panel Diagnostics show the current Wi-Fi policy, last reason for
leaving reduced operation, cumulative policy seconds, transitions, idle
reconnect attempts and policy errors. The duration measures policy time.
Actual modem sleep cycles and battery consumption require hardware tests.

### PM7 watch checks

1. With Screen Off set to Never, verify that the display remains on with
   saving disabled and blanks at the selected delay with saving enabled.
   Wake the watch and confirm that Never is still selected.
   On battery, set a five-minute delay and connect to Wi-Fi. Let the
   display blank and wait six minutes. Wake by motion and check Diagnostics
   for a Wi-Fi idle entry and wake reason. Check that the link survived.
2. Repeat with Track Logger active. Verify that GPS samples continue and
   that Wi-Fi savings remain available even though the CPU cannot sleep.
3. Run a background weather request or time sync while idle. Verify the
   request completes and Wi-Fi returns to reduced operation. Check LAN
   Panel transfer continuity across the idle deadline and retest AP mode.
4. With Auto-connect enabled and Vault permitting access, disconnect the
   access point and check the retry counters. Restore the network, then
   test Wi-Fi Off during an outage. Repeat with Auto-connect disabled,
   comparing disconnected Auto and On. Verify no unwanted radio restart.
5. Disable Wi-Fi modem sleep and repeat. Confirm no new PM7 entries or
   retries. Compare power under equivalent signal, load and screen time.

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

PM1 through PM4 and PM7 have firmware and simulator changes awaiting hardware
validation. The agreed order after Wi-Fi is PM8, PM6, PM10, PM9, PM11, PM5
and PM12. The existing motion interrupt path still needs hardware tuning.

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
