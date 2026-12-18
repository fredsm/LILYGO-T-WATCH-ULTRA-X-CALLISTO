# Consolidated runtime performance regression

Compare the same firmware variant, layout, CPU mode, brightness, SD card,
radio configuration and Panel connection. Use the latest dev artifact after CI
passes; no incremental flashes are required.

| Scenario | Record / verify |
| --- | --- |
| Cold boot, 60 seconds idle, radios off | Internal heap free/largest/minimum, PSRAM used/minimum, UI stack headroom, reset reason |
| Same baseline with Wi-Fi and Panel | Repeat the memory snapshot; verify login, reconnect and HTTPS through the reverse proxy |
| Navigate every menu; first and second opening of Calendar, Nodes, Channels, Time Tools, NFC Write, Pager, Mouse, analysis tools | Correct first-open content, Back/Home origin, no blank screen or restart |
| Tools Manager and shortcut editor, 10 enter/back cycles | Discard unsaved edits, verify persistent settings unchanged, compare free and largest blocks |
| Waterfall twice then Home | Waterfall owner rises during use, returns to zero after unload, no stale canvas or radio lease |
| Memory Details / Settings / Tools, 30 seconds drag + momentum with Panel off, then Panel on | Scroll frame count, slow gaps, max gap, LVGL max handler, display corruption/tearing |
| Screen Share half and full, manual and automatic, touch during refresh | Local touch takes priority; auto refresh resumes; protected views remain blocked; remote buttons still work |
| Screen off / wake, alarm, timer, GPS, Wi-Fi/BLE switching, SD read/write | Wake and deadlines preserved, no watchdog/reset or storage failures |
| 15–30 minutes mixed use | Memory snapshots before/after repeated cycles; no progressive loss, stale tasks or allocation failures |

Use **Memory Details → Capture baseline / Compare now** and Panel Diagnostics
before and after the tests. A lower watermark alone is not a leak; compare
current free and largest block under identical workload. Existing UI stack
headroom was approximately 1.5 KiB, so task stack reductions are intentionally
not part of this firmware. Actual DMA timing, radio coexistence and scrolling
must be validated on physical hardware. Revert or investigate any persistent
display corruption, reset, or repeatable loss of free memory before tuning
more aggressively.

## UI stack headroom

The Arduino loop/UI task uses a 10 KiB stack allocated at boot (2 KiB more
internal SRAM than the former 8 KiB default). Diagnostics and Panel show the
configured capacity, observed peak usage, peak percentage and minimum unused
bytes since task creation. Unavailable samples are marked pending; a sampled
zero is critical. Status is Healthy above 2048 B, Warning from 1024 through
2048 B, and Critical below 1024 B. These are informational presentation states
only: no new worker, flash writes, recovery strikes, restarts or quarantine.
Compare lowest internal heap, largest free block and stack watermark across
Maps, Diagnostics, Panel and concurrent Wi-Fi/BLE workload before increasing
the allocation further. A low watermark does not prove a past crash was caused
by stack overflow.
