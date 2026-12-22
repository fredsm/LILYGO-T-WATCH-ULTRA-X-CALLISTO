# Phase 6 validation and performance worksheet

User-reported CI green through P6K, 2026-12-12. No hardware acceptance or measured Phase 6 gains are recorded here. Use a backed-up test card, non-sensitive fixtures, a known-good firmware artifact and the same hardware/host/cable for before/after comparisons. Record firmware SHA and build variant in every run.

## Build gate

- Firmware: pio run -e twatch_ultra.
- Run simulator CMake/CTest and add-on contract workflows using the current repository workflow commands. Review linked memory report, not just build success.
- Key test targets: storage_manager_test, sd_manager_test, usb_sd_transfer_test, panel_api_test, map_geometry_test, map_raster_test, map_ui_navigation_test, map_simulation_test. Confirm names/availability in simulator/CMakeLists.txt.
- New code must fail safely on allocation/admission failure and preserve simulator behavior. No manual CI dispatch without user approval.

## Baseline and targets

Historical user observations (not controlled benchmarks): USB read about 603 KiB/s, write about 150 KiB/s at 8/4 MHz. Treat these only as context, not a comparable baseline. USB rates in diagnostics are callback service-time rates, not host wall-clock throughput.

| Metric | Before | After | Provisional target |
|---|---|---|---|
| SD sequential read/write, 1 MiB | TBD | TBD | Measure; integrity first |
| SD random 512 B read IOPS | TBD | TBD | Measure |
| USB host read | TBD | TBD | 800+ KiB/s stretch |
| USB host write | TBD | TBD | 300–350 KiB/s stretch |
| Panel upload | TBD | TBD | 500 KiB/s stretch |
| Panel download | TBD | TBD | Approach SD read rate |
| UI input latency p95 | TBD | TBD | <50 ms typical interaction |
| Maps first visible tile / viewport fill | TBD | TBD | 30–50% improvement stretch |
| Screen Share capture / transfer | TBD | TBD | Measure half/full/manual |
| Internal/PSRAM largest free block | TBD | TBD | No progressive decline after repeated sessions |
| Idle/active current | TBD | TBD | Measure, same radio/display settings |
| Resets / data corruption in defined stress run | TBD | TBD | Zero |

Targets are engineering goals, not promised results. Record median and worst/p95 of at least five identical runs where practical.

## Hardware checklist

1. Back up SD. Flash the selected dev artifact. Verify boot, PIN/settings persistence, normal radio policy and no automatic map scan. Boot without SD; then mount a card with missing Maps folders and verify repair without data loss.
2. Open SD Manager > Card Maintenance > Storage Health. Run small verification then explicit 1 MiB benchmark. Save throughput, elapsed time, random read IOPS, queue wait/max job and crash history. Never format a card to resolve a benchmark failure.
3. USB: test Windows, Linux and Chromebook independently. Copy 10 KiB, 1 MiB and a large fixture in both directions; compare SHA-256 on host and after watch remount. Record host wall-clock rates, USB callback rates, errors/retries, read-ahead sectors/hits/unused, clock and first-read latency. Repeat at least 10 mount/host-eject/watch-unmount/remount cycles; verify late host access cannot read detached storage. Test random reads and fragmented files. Keep 8/4 MHz ceilings and synchronous writes.
4. Panel: use LAN and direct AP. Test small and large binary transfer, resume after interrupted upload, checksum failure, overwrite authorization, protected files and lock/session invalidation. Verify final contents and recovery checkpoints. Compare manual/1 s/5 s Screen Share; verify capture denies protected screens and memory-pressure requests. Leave Screen Share and compare heap before/after.
5. Maps: local PNG and PMTiles MVT; overlap preference, raster/vector overlay and attribution. Pan/zoom, GPS follow, cross antimeridian, repeat opening/closing, stale requests, missing tiles, corrupt PNG/MVT, low memory. Validate no unsolicited online prefetch and no new radio claim. Test configured online/cache separately and Internet Off. Record first tile, viewport fill and cache pressure metrics where available.
6. Concurrency: Panel upload + Maps; GPS logger + Panel; Maps + GPS + Wi-Fi; Screen Share + SD access; USB request during upload; maintenance while leases active; shutdown/restart/bootloader during pending work. Verify root Task Manager behavior and no force-closing unrelated files. Check upload recovery after handover and remount.
7. Fault recovery: on a disposable backed-up card, simulate missing/unavailable media and controlled interruption; verify generation invalidation, no stale writes and actionable Diagnostics/crash history. Avoid physically removing during writes on valuable media. Confirm bootloader timeout returns to usable state rather than detaching early.
8. Stress: repeat open/stop of Panel, Maps, GPS and radio tools at least 20 times; run mixed workload for 30–60 min; record resets, errors, rejected work, memory peaks/minimum stack headroom, radio status and file checksums. Validate idle/screen-off/wake and power consumption separately. Never infer battery life from CPU loop delay.

## SD Manager navigation regression
Open SD Manager from Tools and Shortcuts. Verify the dashboard does not list
files until File Browser opens. Browse nested folders with direct taps, use
the entry action menu, create/rename/delete a test file, refresh and page
through a large folder. Verify mixed files and folders are ordered by FAT
modification timestamp (newest first), including across page boundaries.
For equal timestamps, names are sorted deterministically; entries without
dates are last. Refresh returns to the newest page, as does a file mutation.
Back from a file action or editor must return to its
parent; Back from the root browser returns to the dashboard. Run folder
initialization and Storage Health; their results must remain on the initiating
page. Cancel format and verify data is intact. Safely eject/remount and check
card status. Open USB Diagnostics while the host is mounted and verify Back
returns to USB SD without changing ownership; then eject and unmount normally.

## Charging-only Smart Power regression
With Smart Power enabled and radios off, repeat idle sleep on battery and a
wall charger before/after full charge. Record CPU light sleep counters and
verify PMU charge/plug/unplug wake does not illuminate the screen. Connect a
computer while asleep, verify CDC enumeration and serial/bootloader behavior,
and repeat USB SD mount, idle gap, read/write, host eject and watch remount.
CPU sleep must not interrupt either USB data connection or storage handover.
Unplug and reconnect a wall charger; confirm light sleep resumes. Active
battery-discharge trials must still be invalidated by external power.

## Acceptance

CI green is necessary, not sufficient. Record actual results, failures and exact reproduction steps. A regression in integrity, security, radio policy or repeated lifecycle stability blocks acceptance regardless of throughput. Performance shortfalls require profiling rather than unsafe speed increases. Preserve test data and sanitized diagnostics; do not commit secrets or personal GPS locations.

## MI1–MI8 local map validation

1. With online sources disabled, select the World (0–5), USA (6–8) and
   North Carolina (9–15) folders. Apply. Check Index Manager for three
   active archives and one candidate per zoom through 15. Inspect each
   archive and check its sample results. Preserve original map files.
2. Refresh twice. Verify unchanged records are reused and only catalog.bin
   is written for archive discovery. Existing active.bin is ignored.
3. Enable Map Debug logging. Pan in NC, cross 5/6 and 8/9 in both directions,
   then repeat the same path. Record first visible and full viewport times.
   Check Index Manager for opens, directory hits, paired reads and cumulative
   read, inflate and render times. Compare against the same route on baseline.
4. Pan outside NC at z9 where USA z8 covers a missing tile. Check lower
   detail credit and return to native detail. Test no coverage beyond three
   parent levels and verify an exact online source still takes precedence.
5. Replace one archive through Panel, then via a USB remount. Verify only
   changed metadata needs inspection. Test SD removal, cancellation, low
   memory, screen off, reentry, and USB handover with a pending tile.
   Check for stale pixels, leaked leases and worker stack headroom.


## Car Finder saved view

With GPS Auto and no other GPS owners, open the empty Car Finder and save a valid location using the larger raised Save button. Confirm the saved view shows Find Car, Map and Clear without a Car GPS claim or navigation hold; configured GPS warm retention may still run. Reopen and blank/wake without acquiring Car GPS. Find Car should claim GPS, hide its button and show the existing arrow/distance; Back returns to the saved view and releases only the Car claim. Verify GPS Off prevents Find, a separate Manual/Track lease survives, Update starts acquisition but preserves the old location until explicit save, Map navigation/back retains its existing routing behavior, and Clear releases the claim. Restore a history entry and confirm the same passive view. Test without SD and with history write failure; the active position must remain usable.

## TRK recorder and Maps validation

1. Start Track Logger with a usable GPS fix, verify Task Manager shows one Track Logger row alongside the GPS radio. Navigate Home, Waypoints and Maps; blank/lock/wake with Smart Power both on and off. Confirm sample count increases without reopening Track Logger.
2. Pause/resume, interrupt the GPS fix, then Stop via Task Manager. Verify a nonempty native .trk in /maps/mapsdata/Tracks and the prior basemap/collection is unchanged. In History select one track, Export GPX, and check /GPS/TrackExports in a desktop GPX viewer; verify segment breaks and UTC/altitude where available.
3. Select the map data root alone (no recorded track), then individually select a native .trk or existing GPX and finally select Tracks from Map Collections. Confirm the layers/Trails list, forward/reverse guidance and collection removal behave as expected. Check simultaneous Maps navigation and logger recording.
4. On a backed-up test card, interrupt a recording, remount and use Recover in Track Logger. Verify only finalized tracks are discoverable, torn block tails recover without duplicates, a corrupt complete block fails safely, and no old track is overwritten. Check explicit GPS Off, SD eject/USB export, shutdown and queue pressure. Validate finalization latency and memory; new native recordings rotate at 8,000 GPS points per file, excluding manual pause metadata. Verify each finalized part, the first point/UTC of the new live trail, the unchanged session totals and GPS lease, and rotation while the SD worker is delayed.
5. Convert a copy of a legacy CSV on desktop and compare session/point counts; elapsed times are not absolute timestamps. Verify the original is unchanged.
6. With a continuous usable GPS fix, stay within 3 m for 15 minutes while Track Logger runs. Confirm the reminder appears on an awake, unlocked screen, and does not create extra track points. Cancel and stay stationary: no repeated reminder. Move at least 3 m and stay again; verify Pause and resume from Track Logger, and Stop saves as usual. Repeat with screen off and PIN locked: no forced wake or unlock; show the reminder on the next eligible awake screen if still stationary. A 15 s fix interruption resets the interval. Cancel the 15-minute reminder and maintain fresh GPS fixes within 10 m of the independent auto-stop anchor until 60 minutes total: recording must stop and finalize through the same pipeline, with no forced wake. Verify the success notice after finalization, and on a backed-up test card, verify a failed finalization directs the user to Recover instead of claiming success. Repeat with movement between 3 and 10 m (only resets reminder), movement of at least 10 m, or pause/resume just before 60 minutes to verify the independent intervals.
7. In Track Logger, verify large buttons fit the visible display. Idle shows Start and Interval only; recording shows Stop and Pause/Resume; saving disables the primary action. With a backed-up SD card containing an interrupted journal, reopen the tool and confirm Recover replaces Start without acquiring GPS. Recover and confirm Start returns. Repeat after remount and when the card is unavailable; an inconclusive read must not present the card as clear.


## TRK-G live layer

Start Track Logger, pan Maps away from the GPS fix and return to the recording area. Confirm the cyan line appears without selecting a collection and grows even with a stationary viewport. Pause/resume, hide via Layers and Apply, leave and reopen Maps, and show again; the logger point count must continue independently of visibility. Confirm only acknowledged samples appear, breaks are not connected, and stopping/failure removes the dynamic layer and returns its PSRAM. Select Tracks to display the finalized recording; verify no double rendering from the live layer. Repeat with low PSRAM, display off/lock, dense tracks and overlapping guidance; measure frame time and recovery without inferring hardware performance from simulator tests.

## NVS-A-G hardware validation

1. Back up/export sensitive records and use a non-erasing flash. Record
   Diagnostics > NVS Usage before upgrade. Confirm PIN, Vault and radio modes.
2. Open Maps Manager; compare active selection, file overrides, all saved
   profiles and provider references. Save one profile and one collection;
   restart and verify. No recursive SD index is triggered by migration.
3. With SD removed, verify Internet/External GPS configuration, last-known
   fix after restart, legacy NFC slots (plain and protected) and BLE rules.
   Confirm Vault lock/grant denial and protected NFC save/read still work.
4. Compare NVS Usage after the watch has settled, been awake/unlocked and
   completed two boots. Only verified migrated keys should be retired;
   ambiguous legacy values should remain. Recovery and startup checkpoints
   must still function if FFat is unavailable.
5. Verify crash history before/after the deferred archive and restart.
   Run failure injection in simulator before deliberate hardware interruption.
   Measure UI stack headroom, input latency and free NVS entries; no measured
   hardware improvement is claimed until verified.


### TRP-A-G track performance and integrity

* Record for four hours at 5 s; count points and compare the native file
  bytes to the expected ~54 KB for ~2,881 eligible observations. Check the
  selected cadence and acquisition availability; do not assume file size
  alone proves correct sampling. Repeat with pause/resume and GPS loss.
* Open the saved recording in History and Map Collections, then pan/zoom
  quickly at overview and street zoom, including the final portion of a
  track longer than 8,192 points. Compare old GPX and new native file
  first-render time, frame responsiveness, stack headroom and PSRAM.
  Repeat with multiple selected tracks and constrained memory.
* Confirm segment breaks never become connecting lines. Exercise lock,
  screen blanking, closing Maps, USB handover and SD eject on a test card.
  Recover a torn block, reject a corrupted whole block, and compare the
  explicit GPX export with the original point count, time and coordinates.
  Verify export cancellation and duplicate name protection.

### PLY-E/F: playback on the physical watch

- Enable saved track, saved waypoint and car-history layers for selected
  collections. Confirm Play is visible only when a dated saved sample
  is loaded (undated legacy records remain visible normally).
- Play a short journey and a multi-day selection; compare the marker
  sequence, turns, waypoint/car events and UTC ordering with the originals.
  Pause, change speed, resume, finish, replay and stop. Confirm one moving
  marker, readable time/progress and usable touch targets.
- Pan/zoom during playback. The overview should remain responsive; normal
  tile reads are allowed during intentional viewport changes, but playback
  itself must not reopen the saved files. Check PSRAM before, during and
  after Stop/finish, and compare UI responsiveness with normal Maps.
- Repeat from temporary Track Logger and Waypoints history selections.
  Back first stops playback, then returns to the originating history.
- While playing, power off/lock, remove/change SD, change the Vault session
  or disable the relevant tool. Playback must stop without stale markers
  or references. Confirm that an independent live recording continues.

### PLY-G/H: Car Finder selection and final playback validation

- Open Car Finder > History > Select files for map. Select files across
  pages; Back and View on map must remain reachable while scrolling.
  Confirm that selecting/deselecting or returning from Maps does not change
  current car location, history files, permanent map collections or layers.
- With the persistent car-history layer and an individual car file disabled,
  explicitly select that file. Only the selected files should appear in
  the temporary map. Confirm encrypted files still require Vault access;
  missing/denied files report partial results and undated-only views do
  not offer Play.
- Play, pause, finish, replay, Stop, and use physical Back twice to restore
  the chosen file set. Repeat with multiple dated and undated files.
- Try leaving/locking the watch during a pending file listing. Eject or
  remount SD, change Vault session or disable Car Finder while viewing or
  playing; old file-list and map results must not be published afterward.
- Repeat playback with all three saved layers from normal Map Collections,
  including competing multi-day tracks and many discrete events. Verify
  UTC ordering, direction changes, screen redraw comfort, no additional
  playback data reads, and PSRAM recovery after completion and repeated
  entry/exit. Compare with live logger left running.


### PLY-I/M: proportional playback and completed-pause metadata

- Open old CTRK1 and recorded GPX tracks without modification. Save a new
  CTRK2 trip with manual pause/resume and export GPX; count only actual
  positions. Confirm ordinary record size and stationary filtering remain
  unchanged. An old firmware downgrade cannot read CTRK2 tracks.
- Record a trip with an extended stationary period, a manual pause, and a
  GPS reception outage. On playback the known manual pause should consume
  only minimum marker cadence, while the other within-file gaps consume
  proportional time. Confirm explicitly split paths remain disconnected.
- Load several daily trip files separated by overnight gaps. Confirm brief
  end transitions, no overnight waits, chronological timestamped waypoints
  and parking events, and global 2�30 s target at 1x. Try overlapping files
  including one paused file; time covered by the other file still counts.
- Test unknown UTC, a clock correction during pause, a stop while paused,
  heavy SD queue pressure and interrupted checkpoint around resume. Confirm
  no fabricated pause duration or location and that Recover does not
  duplicate or discard acknowledged points or verified metadata.
- Test a heavily thinned track and many data sources at each speed; confirm
  the actual pre-gap location is favored when quota permits, touch remains
  responsive, the final marker remains visible, and memory is released on
  stop, completion, map exit, SD eject, Vault/session or policy change.
  Confirm no new SD reads when playback advances. Record duration and
  PSRAM/stack headroom on physical watch; simulator is not a hardware test.


### Playback scrubber and floating controls

- With coordinates/zoom enabled and GPS acquiring or using a last-known fix,
  check that the centered top badge fits zoom and coordinates on one line
  above Search and avoids the curved display edges. GPS status should be
  visible below Search, including when coordinates/zoom are disabled.
  Verify Play is reachable at lower left.
- In playback, check the date/status contrast, upper-right red close (Stop)
  button, bottom scrub panel, and pause-left/speed-right touch targets on
  the physical watch. Drag across both label rows and the bar; each must
  operate the same slider, without panning the map.
- Scrub while playing, paused and finished. Holding the slider must suspend
  progression; release resumes only when originally playing. Verify the
  UTC label and marker change, and an off-screen sought location recenters
  without changing zoom. The slider selects actual retained samples.
- Manually zoom/pan, allow playback to finish, then Replay. Zoom, center and
  animation speed must remain unchanged. Stop or SD/Vault/policy invalidation
  during a drag must clear controls safely, with no stale reference access.

### Live playback

- Start a recording, enable Live Tracker and move at least twice. Open
  Live play, verify the cyan marker, timestamp, pause/resume and scrubber.
- While paused, move, wait through the normal SD checkpoint, and verify
  that new points are recorded and persisted while the replay range stays
  fixed. The red X must close playback without stopping the recorder.
- At an 8,000-point file rotation, the overview should keep its original
  points until closed. Reopening should use only the current new part.
- Confirm saved Play remains independent and no track-file reads are
  requested by live marker advancement. Verify PSRAM returns on exit.


## BLE Smart Link Stage 4A-4C

Before moving to persistent ownership, run the foreground enrollment and
trusted reconnect acceptance steps in [Smart Link v1](../phoneapp/SMART-LINK.md#trusted-phone-enrollment-and-foreground-reconnect-4a-4c).
Repeat after reboot and Android private-address rotation, with a changed or
missing OS bond and a different phone. Verify no trusted GATT/CoC data
access prior to bond matching, no background advertising, and no
unrelated bond removal on Forget. Repeat radio Off, screen lock, cancellation
and failed enrollment while other radio tools exist; confirm lease recovery
and memory after repeated sessions. Existing Wi-Fi exclusion and Smart Power
behavior must be unchanged in this checkpoint. Record actual results before
enabling continuous reconnection.


## BLE Smart Link Stage 4D-4F

After consolidated firmware and simulator CI, validate with the intended
Android handset:

- Enable Keep connected after trust enrollment; confirm the opt-in persists
  on normal reboot and is suppressed in boot recovery until explicitly
  enabled. Close the Bluetooth screen, lock and turn off the display.
- Verify fresh CoC and GATT fallback service probes, long-lived session
  beyond 120 seconds, reconnect backoff, failure on missing/bad probe,
  mismatch, new pairing or security downgrade. No automatic echo, no old
  generation traffic, no change to unrelated bonds.
- Observe discovery timeout, retry intervals, competing scanner continuity
  while connected and the short host-recycle gap on disconnect. Reconnect
  briefly pauses existing passive scanners for GATT registration; a separate
  non-scan hold defers registration. Check preserved scanner ownership
  after host recycle; test failed stop and restart, manual ON and radio Off.
- Verify exclusive Mouse/GATT Explorer/test ownership, UI Wi-Fi yield and
  worker retry without overriding manual/scanner owners. Stop from Task
  Manager and verify durable opt-out. Confirm the NVS error is visible and
  new sessions are blocked in the current boot after failed revocation.
- Observe PM8 actual/requested interval and latency during transfer, idle
  and competing scan; check five-second quiet period and peer refusal.
  Measure battery current, heap and longest startup/reconnect time across
  repeated cycles. The pinned SDK still lacks BLE controller sleep.


## Connectivity Manager Stage 5A-5C

- Run the simulator BLE manager target with legacy Stage 4 phones, GATT
  and CoC gateway-capable peers, and the pure route and request fixtures.
  A phone offer is not a usable gateway in this checkpoint.
- With Internet Off, verify local Wi-Fi remains eligible while Internet
  selection is denied. With Internet On, confirm existing connected Wi-Fi
  is preferred without forcing radio transitions or overriding owners.
- Pair the Android test client with GatewayServices; verify both transports
  carry the same query and correlated reply. Confirm cellular/Wi-Fi and
  no-network reports, permission denial, stale status after 120 seconds,
  and explicit refresh. No URLs, credentials, network identifiers or
  location should be retained or transmitted.
- Disconnect/reconnect, revoke trust, Bluetooth Off, radio job/session,
  suspension and malformed or delayed replies must never expose old
  capability or gateway status. A legacy Stage 4 phone remains connected
  without receiving gateway records.
- On hardware, verify status-only operation does not increase radio
  duty cycle through periodic polling, and existing Wi-Fi tools continue
  using their previous destination and TLS protections. The Android helper
  is source only, and Internet forwarding is not yet testable.
