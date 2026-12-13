# Diagnostics tool logging

Open **Diagnostics → Tool logging** on the watch or in an authenticated Panel session. Select Global or a tool, choose **Record through**, and save. A tool set to Inherit follows Global. Off suppresses that source, including Fatal events. Global Off still allows explicit tool overrides. The separate Crash History recorder remains independent.

| Setting | Events admitted |
| --- | --- |
| Fatal | Abnormal restart detected on the next boot |
| Error | Fatal plus failed operations |
| Warning (default) | Error plus warnings such as invalid tiles and UI stalls |
| Info | Warning plus launches, radio policy changes and lifecycle events |
| Debug | Info plus screen loads and high-volume timings |

**Show through** only filters records already collected. The watch refreshes the latest ten entries once per second when idle. Older entries use a sequence cursor. Panel loads twelve entries per request. Refresh starts again at the newest page and resets the filters. Export fetches remaining pages and downloads filtered JSON. Heavy activity can overwrite older entries during paging. View-only sessions can read and export sanitized events. Only control sessions can change levels.

For Maps troubleshooting, leave Global at Warning, set Maps to Debug and enable Storage Debug if transport timings are needed. Reproduce the issue, export logs, then restore Inherit. Boot IDs group records by restart. Timestamps are milliseconds since boot. The simulator samples uptime on its UI tick. The watch displays boot IDs in hexadecimal and JSON uses decimal.

## Diagnosing SD folder initialization

Choose **SD Manager** under Tool logging. Save **Debug** to capture the request source, submission, worker start, existing directory checks, new folders, failures and elapsed times. At **Info** the folder log shows creations and skips routine existing-directory checks. The default **Warning** captures admission problems and errors. The separate Storage source reports general job timing.

Use **SD Manager → Card maintenance → Initialize T-Watch folders** or **Panel → SD Manager → Initialize folders**. Both report total counts and a Maps subset, followed by the first failure if any. A card with only `/maps` and `/maps/mapsdata` in its Maps tree should show 9 created and 2 existing. Startup and remount also repair folders, so the first manual check may already show 11 existing. A second successful run should create zero. No test requires deleting maps or formatting the card.

A blocking file is left untouched. A failed create means the filesystem rejected mkdir. Verification failure means the folder could not be reopened and confirmed as a directory. Check the earlier log entries for parent failures. A busy or rejected request can stop before the worker starts. Remount failures increment the storage failure counter without taking an otherwise usable card offline.

For watch testing, try creating a new folder at the root and under /maps, then run **Storage health → Run read/write test**. The small test writes 512 bytes, closes the file, reopens and compares its size and contents, and removes the temporary file. It refuses to overwrite an existing test file. A zero-byte file alone does not establish that cluster allocation works.

The watch reports the mounted SD volume's FatFs mkdir result. FR_DISK_ERR (1) indicates a low-level I/O failure, FR_NO_PATH (5) a missing parent, FR_DENIED (7) denied creation or a full directory, and FR_WRITE_PROTECTED (10) write protection. An existing manual destination is rejected as FR_EXIST (8) before writing. Check the earliest parent failure before interpreting follow-on errors. Local SD write errors may also carry the last card response, a response timeout or a programming timeout. No sector number, user filename or payload is logged. A missing token does not identify a cause.

Only fixed IDs from `sd_folders.h` are logged. The display and Panel export expand those IDs to the predefined directory names. User-selected paths and filenames are never part of the event. Folder IDs are append-only. The one-byte detail field stores a folder ID for folder events and a response code for SD driver write errors.

## Adding events

Include `diagnostic_log.h` and add a single call in task context.

```cpp
CALLISTO_LOG(ToolId::Map, Warning, InvalidTile, millis()-tile_started);
CALLISTO_LOG(ToolId::Vault, Info, VaultLocked);
```

The guard skips duration evaluation for disabled levels. Append fixed event IDs before Event::Count and matching display strings in diagnostic_log.cpp. Keep IDs stable. Only elapsed milliseconds belong in the optional argument. Never pass strings, identifiers from user data, paths, network addresses, coordinates or credential material. Do not call from an interrupt, panic handler or inside a critical section.

Catalog launches that switch screens include synchronous launch time. Registered screen loads also emit Debug events. Storage job duration excludes queue wait. Maps tile time includes queue wait through worker completion. Panel request time measures dispatch only. UI stalls report the observed gap. Untimed events have zero duration. A measured operation shorter than a millisecond can also report zero. Additional coverage includes SD operation results, radio mode saves, GPS leases, Vault auto-lock and abnormal restarts.

## Bounds and recovery

- Diagnostics owns a 128-record PSRAM ring and two 12-record journal buffers, together capped at 3,200 bytes. Producers use a nonblocking lock attempt. Dropped counts contention and overwritten counts ring eviction. PSRAM failure disables logging.
- The telemetry task uses a 4 KiB stack and writes Fatal and Error history to internal NVS independently of SD. It attempts the first dirty write on its next pass and limits subsequent attempts to one per five minutes per boot. Unsaved events can be lost on power loss or reset. Crash History remains the primary reset evidence. No panic-time writes.
- Explicit settings changes use a separate NVS key. Failed saves leave the active policy unchanged. A changed catalog fingerprint invalidates old settings and history to prevent attribution to the wrong tool. Simulator NVS lasts for one process.

## Validation

Run CTest targets `diagnostics_monitor`, `panel_management_policy` and, when Node is installed, `panel_logging_ui`. The Panel test also runs with `node simulator/tests/panel_logging_test.cjs`.

On hardware, compare linked flash size and internal heap against baseline. Check telemetry stack headroom during NVS writes, radio startup, simultaneous Panel and Maps activity, and repeated opening and closing. Confirm settings and flushed severe events survive boot without SD, the pending indicator clears after the cooldown, and view-only sessions cannot change settings. Review the export for sensitive values and record dropped and overwritten counts under load.
