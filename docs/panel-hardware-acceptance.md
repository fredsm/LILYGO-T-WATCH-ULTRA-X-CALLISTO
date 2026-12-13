# Panel hardware acceptance — dev

Panel is request driven; no new firmware polling task is introduced. Use a locally
unlocked watch with a configured PIN and an existing Panel Vault login. Test the
same firmware build in AP and LAN modes. **Do not use a production SD card for
destructive tests.**

## Acceptance checks

- Start AP; verify HTTPS at `192.168.4.142`, DHCP in `192.168.4.0/24`, and a
  ten-character alphanumeric password. Save the WiFi network on a phone, stop
  and restart Panel, then reboot the watch and repeat. Verify the same SSID and
  password reconnect, but a new pairing code and TLS certificate are generated.
  Verify LAN mode still uses the connected network address.

- Pair using the six-digit code and Vault Panel credentials. Wrong credentials or
  code must fail. View-only sessions cannot change tools, files, or PIN approvals.
- Switch between every sidebar group 30 times; include SD, Vault, Layout, API,
  Add-ons, GPS status, Time Tools, Tasks and Diagnostics. Verify back navigation,
  Panel uptime, Wi-Fi connection, watchdog and heap/largest free block.
- Create a scratch directory and nested file; edit UTF-8 text, upload/download a
  binary file, rename, copy, move, and remove the directory tree. Verify byte-for-
  byte round trip. Test cancellation and USB ownership. Protected databases must
  reject raw reads/writes/deletes; protected settings edits require local PIN.
- On a disposable Vault record/card, attempt read/save without approval, then
  approve the correct target. A consumed authorization must reject another read
  or edit. Sensitive card deletion remains local; keys/files are not revealed.
- Start/pause/resume/reset a countdown and stopwatch; confirm state and alerts
  on the watch, including when the Panel tab is closed. Check alarm time, alert
  settings, Calendar and GPS status. Start and release only the manual GPS lease;
  verify other GPS owners remain active. GET status must not start the receiver.
- Screen Share: test full/half resolution, manual/1/2/5/10-second refresh,
  100 refreshes of an unchanged screen and 100 of a changing screen. Static frames
  should report unchanged when pixels match. Check physical gestures, remote
  gestures, screen switching, lock, sleep, protected screens, session expiry,
  hidden browser tab and stop/restart. Check Power/Back on the preview's left and Home below. Verify no leaked Panel frame allocation.
- Run 30 minutes of half-resolution sharing at 2 seconds while navigating;
  repeat at full resolution. Half resolution should use lossless packed frames when smaller; compare transfer size and latency on the same screen. Compare Memory/Diagnostics before and after.
  Perform a longer two-hour mixed-use soak and record reboots, failed requests,
  idle/active heap, largest free internal block, and capture/transfer latency.

- Check sidebar order and vertical scrolling on desktop and phone; open each radio page and use the available watch-style controls.
- Open Settings → Backup & Restore repeatedly: opening the page must not submit an SD job. Select List backups / Refresh separately and check the empty and populated cases. Create a configuration backup, inspect it, download it, then restore the same-build backup with physical PIN approval on a test SD. Repeat with low available SRAM and confirm the panel reports memory/storage busy rather than resetting. Record reset reason and stack high-water marks if a reset occurs.

## Recording results

| Build / mode | Duration | Resets | Largest SRAM before/after | PSRAM before/after | Notes |
|---|---:|---:|---|---|---|
| | | | | | |

Hardware results are intentionally not marked as passed until a physical watch
has completed them. The simulator tests cover policy and allocation lifetimes,
not ESP32 Wi-Fi/TLS, battery, or watchdog behavior under real load.

## Session continuity

- Use 30 minutes with 5 minute idle. Transfer a test file for over 5 minutes,
  lock during transfer, verify the completed file and confirm screen sharing
  ends. Check that new sign-in and protected actions require local unlock.
- Use the header extension during transfer. Compare the new countdown with
  the watch and verify the original deadline passes without disconnecting.
- At five minutes remaining dismiss the prompt once. Check that transfers
  continue and the deadline holds. Repeat with confirmation, including a
  view-only session, and verify permissions do not change.
- Leave a non-polling tab idle for 5 or 15 minutes. Verify the browser shows
  a pause, the watch retains its deadline and protected controls are blocked.
  Resume from the unlocked watch, check the connection and verify permissions.
  Repeat through hard expiry and confirm that the browser cannot revive it.

## Transfer recovery and throughput

- Upload the same 12.2 MiB test file through direct LAN HTTPS and the proxy.
  Record wall time, transfer diagnostics, reconnects and free internal RAM.
  Download and compare checksums. Repeat at 50 MiB and 100 MiB if space allows.
- Interrupt a binary frame before acceptance and after acceptance but before
  the browser receives a response. Check for a single confirmed write per
  offset, continued progress and a correct final checksum.
- Refresh the browser mid-transfer and wait for any abandoned reservation
  to clear. Use Resume upload. Try a changed file first, then the original.
  Verify an existing destination remains intact until final publication.
- Test cancellation, media swap, pause and session expiry. Never reuse a
  transfer from a different session or card without a verified checkpoint.

## Phone QR sign-in

- Start LAN with View only. Scan on the same subnet and verify the current
  watch IP and full certificate fingerprint. Confirm automatic Dashboard
  access, a clean address bar and View only restrictions.
- Repeat with Management in direct AP mode after joining the watch WiFi.
  Confirm the QR uses the AP address. Check that screen sharing and
  screenshots cannot capture the QR.
- In a fresh browser, verify replay fails after redemption. Verify unused
  codes fail after 60 seconds, display off, lock, leaving setup, pause,
  replacement or stop. Check that lock preserves an established session.
- Request **Show login QR** and cancel the PIN challenge. Confirm no new
  code appears. Retry with the PIN, select **Manual login** and verify
  username, password and the six-digit code still work.
