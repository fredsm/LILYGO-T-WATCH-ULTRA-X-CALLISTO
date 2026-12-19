# Smart Power Save Mode

## Standard watch firmware and simulator

Build the watch as usual with `pio run -e twatch_ultra`. This path uses the
installed Arduino SDK. No Docker or custom SDK is required. The add-on build
inherits the same policy. The simulator models the standard policy.

Smart Power Save Mode in Settings defaults to Off. Its switch persists
in internal NVS independently of the CPU setting. Off keeps the CPU awake
even after the display goes dark. Select Show beside the switch to read
the details and adjust the delay, polling and radio settings. Back returns
to Settings. Panel Settings offers the same controls under Show.
Choose 1, 5, 15 (default), 30 or 60 minutes without input. The earlier of the
screen timer and the power saving delay blanks the display. Even with Screen
Off set to Never, the saving deadline blanks the screen. The stored timer
stays unchanged. Turning off Power Saving restores Never. PIN timing and CPU
frequency settings remain independent.

The battery on the watch face and PIN keypad has no leaf with Smart Power
off. A green outline means enabled and waiting. A filled green leaf means
the watch is in Power Saving, including a motion glance with the CPU running.
A touch or button returns to the outline. A glance before the idle deadline
also uses the outline. The icon reads existing state and adds no timer.

The watch reports Awake, Power Saving or Deep Sleep. A blank display can
still mean Awake. During Power Saving the CPU can sleep automatically once
the display has been off for five seconds and all blockers have cleared.
Diagnostics counts total Power Saving time including time in CPU sleep,
and reports CPU sleep time separately. The former Allow light sleep
preference is ignored.

Reduce idle polling, Wi-Fi power saving and Bluetooth power saving default
to enabled under the master switch. Slower Bluetooth UI polling also requires
Reduce idle polling. Mouse advertising can slow independently. The Wi-Fi switch controls extra idle behavior. Both switches
can be off and the connected station still uses minimum modem sleep.

- Panel and USB SD pause power saving while the display timers continue.
  AP keeps its radio session. LAN requests full Wi-Fi performance from
  startup through idle pauses, even with the display on. Closing Panel
  allows idle savings again when eligible.
  When work ends, existing idle time counts.
- For an eligible idle Wi-Fi station, request maximum modem sleep.
  The CPU stays awake. Quiet Wi-Fi,
  Bluetooth or pending motion work can use a 20 ms UI loop delay instead of 5 ms.
  Driver traffic, storage operations and other blockers defer slower polling.
  An unrelated GPS lease can block CPU sleep while allowing idle Wi-Fi
  modem savings. Radio jobs, Panel and USB SD take precedence. Radio managers
  retain their normal leases and Auto / On / Off policy.
- GPS and LoRa keep their existing radio leases. Track Logger continues through
  screen blanking, automatic PIN lock and navigation away from its screen in either power mode. Reopen
  Track Logger and tap STOP, or stop its Task Manager entry, to finalize GPX.
  Turning GPS off, disabling the tool or shutting down stops recording. Smart Power can suspend
  a manual-only GPS session under the conditions described in PM9 below.
- Once blockers clear, use the existing explicit light sleep and wake paths.
  Motion Wake defaults to On. Motion restores a dimmed screen in place.
  In active Smart Power, motion from a blank display shows the watch face
  for five seconds. The CPU runs to draw the clock. Motion leaves the PIN
  lock, inactivity deadlines and radio policies alone. A second movement
  does not extend the glance. After it ends, movement is ignored for 700 ms
  to avoid immediately relighting the screen. A touch or either button
  restores normal operation, subject to PIN checks. The first button press
  is consumed. Alerts can take over the display without extending PIN time.
  In normal Awake mode (including before the enabled Smart Power delay),
  motion, touch and button wake retain the unlocked current screen. Motion
  restarts the display timeout without extending the PIN deadline. The
  five-second clock glance remains the behavior in active Smart Power or
  when the watch is locked with Smart Power enabled.
  After the Smart Power idle delay, the watch pauses the normal 10 Hz
  accelerometer stream and requests a BHI260AP motion event on GPIO8.
  Tilt detector 48 is preferred. Smart Power uses only interrupts even
  when another service keeps the CPU awake. No accelerometer stream runs
  alongside the wake event.
  The normal hardware event loop checks the sensor FIFO while the CPU is
  awake. In light sleep, EXT0 wakes the CPU and the same FIFO callback
  confirms movement before the display lights. Silent wakes retain the
  interrupt configuration. User activity restores normal sensing.
  Before arming, the driver checks the sensor interrupt polarity, level mode
  and FIFO interrupt masks. An asserted GPIO8 blocks sleep admission. If
  the edge was missed, the UI checks the FIFO at most once per 100 ms while
  the line stays high. The level alone never lights the screen.
  If no interrupt is available and the sensor is cleanly stopped, Smart
  Power can sleep with the other wake sources. Motion cannot light the
  display in this state. The driver retries transient failures after 60
  seconds when awake, without adding a timer wake. Motion Wake Off
  disables both sources. Deep sleep still has no motion wake source.
  USB host connections, USB SD ownership, imminent deadlines, peripheral activity and bus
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

## PM2A and PM2B adaptive CPU

Enable Adaptive CPU under Settings > Smart Power > Show or in Panel.
It defaults to Off and persists as watchidle/save_cpu. The CPU Frequency
preference in watchpower/cpu_mhz stays unchanged. Auto keeps its existing
governor. With a fixed selection and this option enabled, the watch can
temporarily go above or below the selected MHz during Smart Power.

When light sleep is blocked, the UI samples the existing per-core counters
about every 500 ms. No extra task or timer is allocated. The standard
governor selects 80, 160 or 240 MHz from the busier core. It requires five
seconds of consistent low demand and headroom before slowing down. Invalid
windows break that dwell. Observed radio work, busy BLE consumers, audio,
storage, add-on blockers and imminent deadlines can request 240 MHz.
Panel and USB SD pause Smart Power and restore the selected frequency.
Wake, disable and sleep entry also restore it. Failed restoration retries
at most twice a second. A new saved CPU selection supersedes a pending retry.

Watch and Panel Diagnostics report temporary operation, entries, restores,
boost requests and failures. The counters survive normal wake. A boost
request may occur while already at 240 MHz.

### Adaptive CPU watch checks

1. Choose 160 MHz, Bluetooth On with no tool, Adaptive CPU enabled and a
   five-minute delay. On battery, leave the display off past the deadline
   plus ten seconds. Wake and check 160 MHz, Smart CPU entry/restore counts
   and time sampled at 80 MHz. Verify the fixed selection after reboot.
2. Repeat with a GATT consumer and with GPS logging. Check boost counts,
   track continuity and display responsiveness. Repeat during USB SD and
   Panel sessions. Compare against Adaptive CPU off and CPU Frequency Auto.
3. Remove the radio blockers and confirm normal light sleep and alarm wake.
   Measure current separately under matched workloads.

## Radio power interface and PM7 Wi-Fi

The UI reads radio_power_status for each RadioKind. Configured mode, actual
power, current consumers, supported actions, last wake and policy counters
are separate. A manager that does not support a transition rejects it.
Wi-Fi and Bluetooth support reduction and restoration. Existing jobs and
sessions keep their normal admission and cleanup. No new background task,
credential store or SDK is required.

| Station profile | ESP32 policy | When requested |
|---|---|---|
| Performance | WIFI_PS_NONE | LAN Panel, Wi-Fi discovery, monitoring, Wi-Fi surveys or ESP-NOW |
| Normal | WIFI_PS_MIN_MODEM | Awake, either saving switch off, routine jobs, cooldown or fallback |
| Power Saving | WIFI_PS_MAX_MODEM | Both saving switches on, idle deadline reached, connected and free of consumers |

- WIFI-PM1 uses Normal by default in Auto and On. Off is a hard cutoff.
  The station requests a listen interval of 10 access point beacons before
  association. Switching profiles does not reconnect or rewrite credentials.
  Longer intervals can delay incoming packets and miss broadcast traffic.
  Wi-Fi power saving also controls managed reconnects, release
  of unused Auto stations and slower polling with Reduce idle polling on.
  The stored save_wifi preference is unchanged.
- WIFI-PM2 takes over reconnects only on a previously connected station with
  both saved Auto-connect and SDK reconnect enabled. Idle delays are 15, 30,
  60, 120, 240 and then 300 seconds. A network job preserves the pending
  deadline. A temporary job can reconnect the same station and leave it
  connected. On wake, a missed link loss triggers a connect request before
  handing control back to Arduino. Driver restarts invalidate the old link.
  Wi-Fi Off, a disabled tool, disabled Auto-connect and locked Vault prevent
  idle retries.
- WIFI-PM3 requests WIFI_PS_NONE for LAN Panel, Wi-Fi discovery, active
  Wi-Fi monitoring, Wi-Fi surveys and ESP-NOW. AP operation is separate
  from station modem policy. Weather, time sync, API requests and maps use
  minimum modem sleep. At job or session end the manager rechecks active
  owners before restoring the default. A shared LAN Panel keeps priority.
  When the last owner releases Wi-Fi, the station stays in Normal for at
  least five seconds. A new job restarts this cooldown on release. The
  next eligible check runs within the usual 500 ms polling interval.
  The global idle timer is independent and does not restart for jobs.
- WIFI-PM4 reads back driver writes and records read, write and verification
  failures. A failed hint leaves the network job running. Rechecks for the
  same target wait at least 0.5, 1 and 2 seconds, then 30 seconds between
  attempts. A changed target or driver restart clears that delay.
  A link loss observed in Power Saving or a failed maximum sleep request
  starts a five-minute fallback. Normal is requested immediately and
  Performance remains available. After fallback, all idle conditions must
  still be satisfied. A link loss alone cannot identify the cause.
- WIFI-PM5 exposes the requested and observed driver settings, consumer,
  last performance request, last modem error and reconnect countdown on
  the watch and in Panel Diagnostics. Opening Panel or waking the screen
  changes the policy. Use cumulative time and transition counts to check
  previous idle activity.
- WIFI-PM6 distinguishes USB power from USB SD. Charging-only power now
  permits CPU sleep after a five-second USB enumeration grace period.
  A connected/enumerating USB data host (including CDC without an exposed
  card) still vetoes CPU sleep; USB SD pauses all idle optimizations.
- A disconnected Auto station without Auto-connect may be released after
  30 additional idle seconds. The lifecycle worker rechecks the connection
  and radio ownership before stopping the driver. On retains power. No
  mode is changed, and a connected station is never released for inactivity.

Watch and Panel Diagnostics show the current Wi-Fi policy, last reason for
leaving reduced operation, cumulative policy seconds, transitions, idle
reconnect attempts and policy errors. The three counters measure verified
station profile time while connected. Diagnostics also shows the configured
listen interval, cooldown remaining, fallback count and remaining hold time.
Actual modem sleep cycles and battery consumption require hardware tests.

### WIFI-PM7 hardware checks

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
5. Disable Wi-Fi power saving and verify that Diagnostics still reports
   Normal with no new idle entries or managed retries. Repeat with
   global saving off. Run network discovery and check that the recorded
   last demand changes and the station returns to Normal afterward.
6. Repeat on a wall charger with radios off; CPU sleep entries and duration
   should increase after the idle and USB enumeration grace periods. Repeat
   with a full battery still plugged in. Connect a computer and verify CPU
   sleep is blocked after enumeration even without USB SD; start USB SD and
   confirm idle entries stop. Test host eject and watch unmount as before.
7. Drop the router during idle, start a background job before the first
   retry, and restore the router after the job ends. Check that the link
   recovers. Repeat while waking the display and after cycling Wi-Fi.
8. On LAN Panel, check requested and observed settings both show Performance.
   Repeat during an upload and a session pause. In AP mode expect N/A.
   Check the last modem error and failure count after each test.
9. During idle, run two routine jobs less than five seconds apart. Look
   for one return to Power Saving after the second job. Compare the time
   spent in each profile before and after the test. Opening LAN Panel
   forces Performance, so use the historical counters for idle tests.
10. Interrupt the router while the watch is in Power Saving. After the
    link recovers, check the fallback count. Verify Normal persists for
    the rest of the five-minute fallback unless Performance is requested.
    Compare battery use and link reliability on each intended router.

## PM8 Bluetooth power saving

The watch and Panel reuse the existing save_ble preference. The idle
deadline, master switch and Bluetooth option gate reduced advertising.
Panel, USB SD, radio jobs and sessions take priority. Bluetooth still blocks
CPU light sleep. On retains its controller and Auto releases unused claims.
The standard SDK has controller sleep disabled. No controller restart,
TX power change or mouse connection parameter update is used to save power.

| Policy | Behavior |
| --- | --- |
| Performance | Preserve timing during pairing, a connected Mouse, scans, GATT holds and other exclusive owners. Veto slower UI polling immediately. |
| Normal | Keep the controller available. Mouse requests 20–40 ms advertising. Return here on wake, disable or during cooldown. |
| Power Saving | Allow 20 ms UI polling when eligible. An unconnected Mouse requests 500–600 ms advertising. Other tools keep their own timing. |

Allow five seconds after observed demand ends before reducing again. The
UI waits for GAP stop completion before starting a different interval.
A rejected slow start falls back to normal speed and delays another attempt
for 30 seconds. A failed stop during restoration retries after one second.
Missing completions time out after eight seconds. A timeout or failed fast
restart uses Mouse's existing failure cleanup. A connection cancels the
advertising transition and takes priority, including before subscription.

Diagnostics distinguishes policy entries from acknowledged slow advertising
starts. Use the cumulative counters after wake. Neither counter measures
battery savings. No peer identifiers or transfer contents are recorded.

### Watch checks

1. On battery, enable both saving switches, set five minutes and leave
   Bluetooth On with no tool. Check idle entries after wake. Confirm the
   controller remains available and CPU sleep did not run during the hold.
2. Start Mouse without pairing. Compare discovery before and after idle.
   Verify slow advertising entries increase and pairing still works. Repeat
   with Reduce idle polling off, then Bluetooth power saving off.
3. Keep a paired mouse connected across the idle deadline. Check the first
   movement and click after wake, then disconnect, reconnect and stop.
   Repeat during the interval change and verify no stuck advertising.
4. Confirm a shared GATT user or active scan prevents slow polling. Check
   Auto release, Off during cooldown, low SRAM refusal, Wi-Fi exclusion,
   Panel and USB SD. Compare battery drain on matched workloads.

## PM8A and PM8B connected intervals

Only an authenticated data transport that explicitly opts in can request
interval changes. No current production tool opts in. The legacy Phone Link
remains disabled. The simulator supplies an opted-in fixture. See the
[transport contract](ble-architecture.md#power-policy-and-future-mobile-data).

| Transport activity | Requested interval | Peripheral latency |
| --- | --- | --- |
| Transfer or competing shared user | 15–30 ms | 0 |
| Routine, awake idle or saving disabled | 45–60 ms | 0 |
| Explicitly idle after cooldown and eligible for BLE saving | 150–300 ms | 2 |

These are requests. The central chooses actual timing. Diagnostics separates
requested and confirmed profiles and counts refusals, timeouts and accepted
updates. Hardware acceptance requires a future authenticated companion.
Verify actual parameters, time to first packet, throughput and disconnects
on each phone. Exercise a rejected update, a burst during an outstanding
idle request and a reconnect. PM8C controller sleep is unchanged.

## Scheduled wakes and diagnostics

During Power Saving the earliest permitted periodic API Tools request
joins the PIN, countdown, snooze, local alarm and NFC deadlines. Only
profiles with an existing interval participate. PIN lock, disabled API Tools
and Wi-Fi Off exclude API wakes. Earlier alarms and simultaneous PIN deadlines
take priority. The wake leaves the screen blank. The existing API scheduler
checks permission again and handles its normal temporary Wi-Fi lease.
A timer wake counts the reason for waking, regardless of request success.
Other background work still requires its own registered deadline to wake
the CPU.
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

## PM9 GPS power saving

GPS power saving defaults to enabled under Smart Power. The owner and fix
rules are in [GPS architecture](gps-architecture.md). On the watch, compare
the GPS Service counters and current for stationary, walking and obstructed
sky conditions. Repeat with Track Logger and Mesh sharing individually.
Confirm a wrist glance leaves suspended GPS off, then verify that a button,
touch or new Maps request restores it. Select Off during suspension and
verify no wake restores the receiver. Measure time to a navigation-ready
fix across at least five repeats with the same sky view, comparing a short
screen blank, a full suspension and offline assistance enabled or disabled.
The last measured time is sampled at one-second resolution.

## PM10F–J motion and sleep diagnostics

Use Diagnostics > Motion Diagnostics on the watch. The test uses the same
event source as Smart Power, with the CPU awake. It does not test EXT0 or
the panel itself.

1. Enable Motion Wake. Start with the watch flat and the display on.
   Tap Test interrupt and hold still for a second.
2. When prompted, lift to 60-70 degrees from horizontal and hold briefly.
   Use the live tilt reading to practice beforehand. The eight-second
   timeout is a listening window, not a required hold. Arm to event includes
   time to notice the prompt, lift the watch and deliver the FIFO event.
   It does not measure the time spent at a specific angle. Sensor 48
   provides a gesture event and its firmware decides when to trigger.
   The XYZ values (sensor units multiplied by 1000) freeze while the normal
   stream is paused. The source is tested independently of that stream.
3. A pass requires both a GPIO edge and the selected motion callback.
   The edge counter taps LilyGo's original GPIO8 ISR. Other sensors share
   the pin, so a GPIO change alone cannot establish movement. The age is
   time since the most recent edge, including ordinary accelerometer traffic.
4. If the end pose confirms rotation but delivery failed, repeat the test.
   The next arm tries the next available source in order 48, 143, 67, 77.
   No rotation is inconclusive. Three unconfirmed EXT0 wakes with healthy
   configuration also advance selection after a retry interval.
   Reset interrupt selection starts over. Choices last until reboot.
   Closing the test or blanking cancels it.
5. Confirm a lift after entering Smart Power gives a five-second glance
   and leaves the PIN and suspended radios alone. Compare CPU sleep and
   motion CPU wake counts before and after. Repeat ten times at 60-70
   degrees with a sub-second hold. Check for false triggers while walking.

### Touch wake

A tap wakes the blank screen before or after PIN auto-lock. The wake gesture
is consumed through release. A locked watch opens the keypad with no digit
entered. An unlocked watch resumes its current screen. Touch is deliberate
activity and ends Smart Power. Motion alone still gives a five-second glance.

In light sleep the active-low touch interrupt shares EXT1 with the buttons.
A missing controller, held contact, low interrupt line or touch setup failure
skips touch for that sleep cycle. Buttons and other enabled wake sources
remain available. Deep sleep still requires a button hold. While the CPU is
already awake, the UI services the existing LilyGo touch interrupt flag.
Touch adds no timer wake or CPU sleep blocker.

On battery, set Smart Power to one minute and Auto Lock to five minutes.
With the watch still, tap after 75 seconds and check Last wake is Touch.
Repeat after auto-lock, then try with Auto Lock set to Never. Confirm the
first tap activates no tool or PIN digit, CPU sleeps complete again after
idle, and an untouched watch has no repeated touch wakes.

### Power cycles since boot

Awake and Saving track operating modes. CPU light sleep overlaps these totals.
Wi-Fi and BLE profile times are independent. BLE uses observations from
existing UI service passes, excluding sleep and long gaps. A disconnected
Auto Wi-Fi station, an idle Auto BLE controller or a driver without a reported
active radio is flagged for investigation. None of those labels authorizes
disconnecting a radio. For motion, panel start to ready measures the display
request through panel readiness. It excludes gesture detection and cannot
verify visible pixels.

Battery tests report the powered radios at the start and end. These snapshots
do not prove continuous use. On battery, repeat a matched idle test with all
radios off, Wi-Fi connected, BLE advertising, and then both. Keep screen and
lock settings, location, signal and motion similar. Record each comparison
before repeating it because only the last result per Smart Power setting
is retained. Compare charge drop per hour and time asleep.

Record counters on the watch before and after a blank-screen trial. Compare
deltas. Disconnect USB and stop Panel before each trial. For the first run
leave BLE On to exercise a running CPU. For the second run switch radios off,
allow Smart Power to engage, wait beyond display drain, then raise the watch.
Repeat at six and thirty minutes with the five-minute delay.

| Reading | Meaning |
| --- | --- |
| Saving entries | Transitions into Saving. A motion glance alone does not start a new cycle. |
| CPU sleep attempts | Final light-sleep calls after admission. The existing Panel key is light_entries. |
| Completed / aborted | Successful returns and rejected or failed calls. Last sleep error retains the most recent nonzero SDK error. |
| Motion CPU wakes | Successful CPU sleeps whose wake reason was attributed to confirmed movement. |
| Motion screen restores | Panel-ready transitions from movement, including when the CPU stayed awake. This does not verify visible pixels. |
| Blocked periods | Transitions from clear to blocked while blank, independent of SDK failures. Last blocked by survives user wake. Active radio names are context and can include other active services. |

Saving with zero attempts means the firmware never reached the sleep call.
Look for the last blocker and elapsed saving time. A Wi-Fi driver can still
be initialized while Wi-Fi mode is Off. Nonzero attempts with zero completions
point to failed sleep calls. EXT0 and GPIO8 interrupts are counted separately
because the digital ISR may not execute during RTC wake. A reset clears all
these counters. Hardware results remain to be measured.

## Motion Wake validation

With Smart Power enabled, blank the display shortly before the idle
deadline. Trigger motion. Confirm the watch enters saving on schedule
even with the watch face visible. Repeat while saving, first with Wi-Fi
connected and then from light sleep. Check that NFC On remains suspended,
the PIN stays locked and a second movement does not restart the five seconds.
Verify that a touch, Power or Back exits the glance. Check that an alarm
during a glance remains visible beyond the original five-second deadline.

SensorLib 0.3.4 on GCC 8 uses a custom callback array. The PlatformIO
pre-build patch bounds dispatch by registered callbacks, keeping the original
packet size for consumers. The firmware workflow tests the patched header
with both one-byte events and packets longer than the callback array.

The driver reads back the selected sensor configuration after arming. While
already awake, it checks again after 60 seconds, or after one second since
the previous check if motion was reported. It schedules no additional timer
wakeups. Failed verification or three EXT0 wakes without intervening confirmed
motion stop the event source and start a 60-second retry delay.
A quiet watch alone never triggers recovery. Failed disarm blocks CPU sleep.

In Diagnostics > Motion Wake and Panel, compare counters before and
after an hour idle, then repeat with short rests between ten wrist raises.
IRQ services count awake sensor service passes, including latched-line retries.
GPIO wakes count EXT0 returns. Neither counter implies movement. Unconfirmed
wakes count EXT0 returns without a matching event. Motion events count
confirmed callbacks, including events during an existing glance. Display
requests count motion resumes from blank. Ready counts completed panel
transitions, which cannot verify visible pixels. Touch and button wakes
must not increment the motion display counters. Confirm the five-second
glance does not restore suspended radios and that touch restores the saved
screen timeout. Record sensor ID, arm failures, checks and recoveries.
Repeat the idle test with a connected Wi-Fi station and then BLE On. Check
for Interrupt while the display is blank using Panel without remote input.
Movement should light the display without disconnecting the radio.
With radios off and USB unplugged, compare arm counts before and after
several silent timer wakes. The sensor should stay armed across them.
Record current and false wake frequency before changing gesture thresholds.

Test with Smart Power Save Mode off first. Blank the display from a tool, wait
one second, then rotate the watch. Check the home screen with and without
a PIN lock. Confirm a dimmed tool stays open and turning Motion Wake off
prevents motion from lighting the display. Repeat on battery with Power
Saving Mode on and other sleep blockers cleared. Verify a light sleep and
wake in Diagnostics, then repeat with Power, Back and both locked and unlocked touch. Check
that movement during deep sleep does not wake the watch.

## Power management roadmap

PM6 adds NFC power saving, enabled by default under Smart Power on the
watch and Panel. The Smart Power idle deadline triggers suspension. Blanking
the display alone leaves the regular radio policy in effect. In Auto, the
last release powers down NFC. In On, the idle rail is held until suspension
and restored on wake. Off always blocks use and cancels pending reads.
Pending manual NFC requests are cancelled at Smart Power entry (NFC-PM-A/B/C); active transactions retain ownership until safe release. A powered NFC
rail continues to block CPU light sleep.

For hardware validation, compare Auto, On and Off with NFC saving enabled
and disabled. Check the rail and current before idle, during Smart Power,
after timer wakes and on user wake. Test cancellation of a waiting read without replay on wake, a
screen change and Off. Verify a late tag stays untouched after 60 seconds
and a successful write releases the writer immediately. Repeat with shared
SPI traffic and check for stalled sessions or unexpected restoration.

PM1 through PM4, PM6 and PM7 await hardware validation. PM8 protects active
connections and adapts idle Mouse advertising. PM8A/B provide the optional
interval framework. Phone integration awaits an authenticated transport. PM10 now manages motion independently of CPU sleep.
Gesture tuning and PM9 GPS thresholds await hardware measurements. PM11 is opt-in pending hardware validation. PM5 scheduling is implemented. PM12 adds on-watch trials. Battery measurements and tuning remain open.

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

## PM11 experimental Meshtastic reception

Settings > Smart Power > Show > LoRa RX sleep (beta) is off by default.
Panel exposes the same watchidle/save_lora_rx preference. The option never
starts the radio. Auto and On allow an existing Meshtastic listener. Off
continues to deny access. A powered rail alone cannot qualify.

Only passive receive qualifies. Disable announcement, telemetry and position
sharing first. Queued sends, replies, relays, pending acknowledgements, DIO1
or BUSY high, an unsuccessful receive start and other SX1262 owners veto
sleep. Existing storage, USB, radio, display, I2C and SPI checks still apply.
Channel scans and live RSSI updates wait until the CPU runs again.

ALDO3 stays on. During light sleep only, DIO1 on GPIO14 uses active-high
GPIO wake. The ordinary RadioLib rising-edge interrupt is masked while
the level trigger is installed, and restored on abort or return. A latched
packet is handed to the UI after the bus guards have been released.
Motion remains on EXT0, with buttons and touch on EXT1. LoRa alone
leaves the screen blank and the PIN and radio policies intact. Normal
Meshtastic message handling, including configured vibrations, still applies.
Wake setup or restoration errors block further LoRa sleep until reboot.
Deep sleep continues to turn the receiver off.

### Hardware acceptance

1. Record the firmware ID and Diagnostics LoRa RX sleeps, wakes and errors.
   Compare disabled and enabled trials on battery with other radios off,
   Panel stopped, no USB, and the same Meshtastic receive settings.
2. After Smart Power entry send spaced numbered messages from a second
   node. Verify reception, no duplicates, no display wake, retained PIN,
   and repeated sleep after the normal five-second grace. A wake counts
   a pending interrupt at resume, not a decoded or authenticated message.
3. Repeat at sleep entry, during wrist lift, during an alarm and during
   Back and touch wakes. Test short bursts and compare against awake RX.
   Compare receiver counts and message delivery separately. The SX1262
   buffer can be overwritten during bursts.
4. Verify that queued transmissions, other SX1262 owners, SD activity,
   USB handover and a connected radio prevent conflicting sleep. Verify
   LoRa Off stops reception. Compare idle current and packet loss before
   considering a default change. Hardware results are pending.

## PM5A–D background scheduling

The UI task chooses a background profile each pass. Saving requires active
Smart Power saving and Reduce idle polling. A motion glance keeps that
profile while the lifecycle stays in Saving. Otherwise interaction, a screen
transition, Panel or USB selects Performance. The remaining passes use Normal.
These profiles only schedule work. CPU frequency and sleep use their own policies.

| Periodic work | Performance | Normal | Saving |
| --- | --- | --- | --- |
| Battery sampling | 5 s | 5 s | 30 s |
| Idle time sync checks | 100 ms | 250 ms | 1 s |
| Alarm and snooze checks | 1 s | 1 s | 1 s |
| Status, RTC cache and SD detection | 1 s | 1 s | 1 s |
| Wardriver service including final flush | 1 s | 1 s | 1 s |

Intervals are targets between eligible passes. Time sync requests, Wi-Fi
address events, GPS power changes, GPS waits and worker results bypass the
idle interval. Weather runs while a request, GPS wait or deferred refresh is
outstanding. The RTC cache advances locally and normally samples hardware
every 30 seconds. Alarm deadlines and sleep wake checks remain independent.
During drags, status can wait 1.5 s and one cooperative job can run every
40 ms. Other slices retain the 4 ms cooperative budget between jobs.

| Work group | Eligibility |
| --- | --- |
| PMU, buttons, touch, motion, power, watchdog, alarm audio | Keep existing input and lifecycle paths |
| Wi-Fi, radio control, GPS, HID, layout, record mirror, assist, API, add-ons | Keep service calls and owner-specific deadlines. Live GPS checks already throttle routine fix inspection to 1 s |
| Scan radio and engine, portal, Panel, serial, screenshot | Preserve dispatch for pending commands, teardown and PIN checks |
| Mesh, Pager, Phone, ESP-NOW | Active sessions, with the separate retained Mesh wake path unchanged |
| AirTag, Flipper, Skimmer, Evil Twin, Flock, Handshake | Nonempty output queue even after a tool stops |
| Threat Radar, Ping, Port | Outstanding vibration or unlogged completion |
| NFC | Reader screen or request, emulator, expired result, write, memory request, saved-view invalidation or MIFARE screen/owner |
| Clock, configuration and Wardriver display updates | Visible screens only. SD recovery and pending writes continue |

Validate a motion glance followed by touch, disabling Reduce idle polling,
an alarm during idle, time sync on reconnect, a background NFC read with an
unclaimed result, and queued writes after leaving a tool. Check power draw
on hardware separately. This batch leaves CPU waits and sleep admission unchanged.

## PM5E–G interruptible waits and light sleep

The firmware uses one static binary semaphore for reduced polling. Back
interrupts, GPS, weather and time-sync publications, and Wi-Fi address
events can end the wait early. Each producer keeps its data in its original
mailbox or latch. Multiple signals can merge safely. The simulator exercises
the shared timing policy and admission rules without blocking its clock.

The usual reduced polling ceiling remains 20 ms. A connected idle Wi-Fi
station can use 50 ms when the radio is the only sleep blocker and the
other services are quiet. The decision is refreshed on the existing 500 ms
power pass. Pending motion work and BLE keep the shorter ceiling.
Alarm, timer, PIN, status, time sync, Wardriver and power checks shorten
the wait. Active UI, Panel and USB keep their existing loop delays.
Only the Back ISR signals this semaphore directly. PMU, touch and motion
still depend on their existing service paths during a cooperative wait.

Light sleep checks for pending Back, time sync, weather and NFC work during
admission and again after arming wake sources. An unclaimed NFC result adds
its 30 s expiry to the wake plan. A timer wake for that cleanup leaves the
display dark. Routine battery, status and sync polls do not wake the CPU
from hardware sleep.

On hardware, test short Back presses, motion and touch before and after auto-lock with idle
Wi-Fi, then BLE traffic, simultaneous alarm and NFC expiry, and retained
LoRa RX. Compare current and input latency before increasing the wait cap.

## PM5H–J maintenance and diagnostics

In Saving with Reduce idle polling enabled, the scheduled API profile scan
and routine time-sync check share a one-second pass while the UI task runs.
An urgent time-sync event runs immediately without moving that pass. A
delayed pass runs once. There is no replay of missed intervals. Manual API
requests, recording completed results, alarms, inputs and pending storage
flushes keep their independent paths. An eligible API schedule already due
at light-sleep admission defers sleep until the UI can process it. Future
API intervals do not arm hardware wake timers.

The cooperative scheduler inspects each candidate at most once per slice.
It resumes after the last inspected job if input, a transition or the time
budget ends a slice early. A synchronous operation can still exceed 4 ms.

On the watch, open Diagnostics and scroll to Background Scheduler. Panel
shows the same fields in Diagnostics and exports them in the diagnostics
JSON. Counters are held in RAM and restart with the diagnostics state.

| Reading | Interpretation |
| --- | --- |
| Profile | Current background policy. Interaction and opening Panel can change it. |
| Saving passes | Shared one-second maintenance passes during Saving. Hardware sleep does not accumulate passes. |
| Jobs run / skipped | Cooperative dispatches and candidates rejected by readiness or ownership checks. Unvisited jobs and failed operations are separate from skips. |
| Idle waits / signals | Reduced polling waits and waits that consumed a signal. Several events can merge and a signal can already be pending. |
| Requested last / max | Requested idle wait limits in milliseconds. Actual elapsed time and energy require separate measurements. |

The simulator exercises shared maintenance timing and the diagnostics UI.
Firmware-only cooperative dispatch and FreeRTOS wait counts can remain zero
in the simulator.

### PM5 acceptance checks

1. Record counters before blanking the screen. Run an idle connected Wi-Fi
   station with Smart Power and Reduce idle polling enabled, without Panel
   or USB. Wake by Back and compare the counters. Check that the requested
   maximum is at most 50 ms. Repeat from reboot with BLE alone for the 20 ms cap.
2. Disable Reduce idle polling. Confirm saving passes and reduced waits stop
   increasing. Verify a motion glance still times out after five seconds.
3. With an existing permitted scheduled API profile, verify completion history
   and no replay burst after a long sleep. Confirm an urgent time sync does
   not postpone maintenance and a locked watch does not start a new API job.
4. Compare slice overruns, input latency, reliable alarm delivery, pending
   SD writes and radio reception under load. Record current separately for
   PM12 using identical screen, radio and traffic conditions.

## PM12 battery trials and hardware acceptance

### Capture a pair

1. Use the same firmware throughout. Choose a screen timeout, brightness,
   motion setting and radio workload. Record those settings and keep them
   fixed. Stop Panel and disconnect USB. Let the gauge settle after charging.
2. Turn Smart Power off. In Diagnostics, find Battery Test and tap Start
   battery test. Leave Diagnostics and use the watch as planned. For an
   idle baseline, let it blank normally. Return and stop the test.
3. Turn Smart Power on. Repeat with the same starting conditions and duration.
   Allow time beyond the configured saving delay. Aim for several hours
   per run. Repeat in reverse order to check for differences caused by
   battery level or changing radio conditions.
4. Review the two results on the watch. Only after stopping the test, start
   Panel and download Diagnostics JSON. The latest accepted Off and On runs
   are stored separately under battery_tests in RAM. Export before repeating
   the same mode or rebooting. Manual deep sleep resets the history.

### Read the results

- The endpoints are fresh PMU battery percentages. The watch does not
  schedule measurement wakeups. While testing, ordinary battery samples
  also check external power. A very brief connection between samples can
  escape detection. Leave USB disconnected throughout.
- A run must last at least 15 minutes and less than seven days. Early Stop
  leaves the test running. Cancel discards only the active run. A detected
  external supply, Panel or USB use, changed Smart Power options, failed
  periodic battery read or rising battery percentage prevents replacement
  of an accepted result. Retry a failed endpoint read.
- The rate is the battery gauge drop divided by elapsed hours, rounded to
  0.1 percentage point per hour. The JSON value drop_tenths_per_hour is
  null below one hour or two points of drop. An unchanged gauge cannot
  establish zero consumption. Current in mA and energy in mWh require
  independent measurements.
- Screen-off, Saving and light-sleep durations overlap. Motion glances count
  as screen-on time and can overlap Saving. Wakes and aborts refer to CPU
  light sleep. The top blocker is the longest observed individual blocker
  during the run. Simultaneous blockers overlap. With Smart Power disabled
  there may be no blocker observations.
- Starting charge, connected peers, radio modes, motion and user activity
  are not automatically matched. Compare only similar runs. A lower drain
  rate is useful only when the intended services remain reliable.

### Hardware matrix

| Workload | Check during matched runs |
| --- | --- |
| Idle, radios off | Screen timeout, lock, Back and Power, light sleep, overnight wake |
| Motion enabled | Repeated wrist glances, five-second blanking, touch recovery after an hour |
| Wall charger overnight | Charge-only light sleep, charge completion at 100%, silent PMU wakes on attach/detach, touch/Power/Back and alarm recovery. Confirm battery trials reject external power. |
| Computer USB | Attach while sleeping, enumerate CDC, serial communication, normal flash/bootloader, USB SD mount/read/write/eject/remount (including idle gaps), then return to a wall charger and confirm light sleep resumes. |
| Wi-Fi station | Reachability, idle modem profile, reconnect latency and service restoration |
| BLE | Advertising, reconnection and transfers with a peer. Verify sleep blockers |
| NFC | Reader cancellation, glance isolation, explicit restart, 60 s write timeout |
| GPS | Stationary suspension and reacquisition. Verify continuous tracking and navigation separately |
| LoRa RX beta | Compare opt-in off/on with a second node sending numbered packets. Record gaps, duplicate delivery and wake errors |
| Alarm and timer | Alarm, snooze and timer delivery during sleep and overlapping motion or radio activity |

For each pair record build, workload, elapsed time, gauge endpoints, screen-off
time, Saving time, light sleep, wakes, aborts, glances, top blocker and service
failures. Keep PM11 opt-in and current wait caps until hardware data supports
changing them. No battery improvement is inferred from simulator counters.

## PM13 Smart Power feature freeze

PM13 closes the current feature scope. Keep further changes to correctness
and regression fixes until the PM12 trials have been reviewed. This freeze
does not certify a build or establish battery savings.

| Phase | Frozen behavior |
|---|---|
| PM13D | Report three completed sleeps under 250 ms in 30 seconds, ten wakes in a minute, eight idle motion events in ten seconds, and touch wake skips when the interrupt line is already low. Burst counters increment once per window. Detection never disables a wake source. |
| PM13E | Flag apparently unclaimed Auto radios after 15 seconds of continuous observations during existing idle checks. A gap over 1.5 seconds restarts observation. Retain the last flagged set for Diagnostics after user interaction. |
| PM13B | Up to eight providers can register cached wake deadlines on the UI task. API schedules use this path. The regular scheduler dispatches work after resume. |
| PM13C | Scheduled GET requests allow up to five seconds of slack to share a wake. Other API methods retain exact deadlines. Keep due and imminent work prompt, respect system deadlines and fall back to the earliest wake above 16 deadlines. Count grouped timer wakes on completion. |
| PM13A | Keep the existing disconnected Auto Wi-Fi cleanup with extra safeguards. Allow Auto BLE cleanup after 30 seconds of unclaimed observations with Bluetooth saving enabled and Wi-Fi down. The worker rechecks ownership and activity before shutdown. The new detector only reports GPS, NFC and LoRa. |

Before release, run the firmware build and simulator suite. On the watch,
check a late BLE claim during queued cleanup, a retained connection, a grouped
GET wake near an alarm, and a five-second motion glance followed by touch or
button input. Compare the watch and Panel counters with the observed events.
Keep interrupt-driven wake, PM11 opt-in and the existing radio mode policy.
