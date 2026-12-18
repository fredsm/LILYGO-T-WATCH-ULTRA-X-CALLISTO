# Global Fault Recovery (GFR)

The ESP32 resets into fresh firmware execution. CALLISTO does not restore the
previous LVGL screen or resume the interrupted instruction. Durable settings,
collections and journals can nevertheless trigger the same fault again when a
tool is reopened, or when boot-time services initialize before Home. GFR preserves those files and settings while imposing a
separate execution policy.

## GFR-A–H

- **A — Recoverable errors:** the existing diagnostic journal remains the
  source of error details. GFR counts admitted error/fatal records in RAM
  (excluding the abnormal-boot report itself). Ordinary failures do not cause
  permanent quarantine or trigger restarts.
- **B — Checkpoints:** reuse independent RTC UI and storage breadcrumbs.
  Catalog launches record the target before initialization; storage jobs with
  explicit identities identify their operation without filenames or content.
- **C - Durable decisions:** a checksummed compact NVS record (namespace
  `gfr`, key `state`) stores a bounded set of stable reference hashes and
  saturating suspected-reset counts. The old 588-byte record is read without
  migration during boot; subsequent saves use 12 bytes plus five per active
  entry. Clearing the final entry in normal mode with no early-reset streak
  removes only this key. Other settings and Crash History remain independent.
- **D — Quarantine:** the existing effective tool policy gates catalog tools,
  child tools and services that already honor it. The first attributed
  panic/watchdog quarantines the suspected identity; no files/settings are
  deleted. Independent Maps index, saved overlay, waypoint, search-index and
  Download Map Data operations have specific admission guards. Ambiguous shared jobs are not
  attributed to unrelated UI tools. A tool named in the breadcrumb is a
  suspect, not a proven source.
- **E — Safe Mode:** three abnormal resets with less than 30 seconds of
  recorded uptime enter a durable Safe Mode. An uninterrupted 30 seconds
  clears the early-reset streak, not the quarantine. Safe startup skips
  optional radio/add-on autostart and automatic SD mount. Existing SD
  recovery quarantine is separate. Diagnostics, Task Manager, Memory Details,
  Settings and Tools Manager remain available for recovery. Exit is explicit.
  A confirmed startup-stage reset enters Safe Mode immediately, regardless
  of recorded uptime. An unattributed panic/watchdog within 30 seconds also
  enters Safe Mode immediately (for example if the first screen load replaced
  the Startup breadcrumb). If a safe startup also fails, a persistent rescue flag
  branches after basic board/display initialization and before SD, settings,
  and normal tool/service initialization. The minimal Startup Recovery screen
  waits for explicit Retry Safe Startup; it cannot bypass PIN protection or
  start normal tools. The normal loop is not entered in rescue mode.
- **F — Recovery Manager:** Diagnostics > Recovery Manager shows one
  quarantined item at a time, its strike count, current trial state, and
  logged error count. Retry grants access for the current boot only; it
  does not launch or replay an operation. After testing, Mark stable removes
  the entry from active recovery state immediately and attempts to save it.
  Explicit Retry, Mark stable and Exit Safe Mode decisions are effective in
  RAM even if flash saving fails. A failed save is reported with the actual
  NVS error and available entry counts; Save recovery state retries writing
  the current list without reinstating removed entries. A reset may restore
  the previous persisted quarantine or Safe Mode. Clearing Crash History
  does not clear quarantine. Invalid metadata enters Safe Mode. The separate
  minimal Startup Recovery screen still requires a successful persistent safe
  startup retry before restarting, to avoid automatically repeating a failed
  startup. No configured tool, radio or security policy is overridden.
- **G — Overhead and diagnostics:** reuse existing RAM, PSRAM, largest block,
  UI/SD stack and reset cause reports. State and trial arrays plus atomic
  admission masks use under 1 KiB of static RAM. Compact serialization uses a
  bounded 372-byte temporary only during a flash transaction; legacy records
  still read directly into existing state. No new task, periodic scanning or
  periodic flash log. Writes occur on abnormal boot,
  a one-time stable streak reset, or explicit recovery actions.
- **H — Regression:** simulator diagnostics tests cover persistent operation
  quarantine, retry reset, successful confirmation, NVS write failure,
  independent layers, root-tool effective vs configured policy, repeated
  early resets, brownout non-attribution and invalid metadata.

## Startup and settings isolation
Boot checkpoints distinguish SD admission, Vault, layout, UI construction,
settings, radio startup and first frame. Map UI creation is lazy in firmware
and simulator; no map screen construction or map settings loading at boot.
A 20-byte internal NVS fallback (watch-ui/fallback) retains the most recently
saved/loaded clock-face presentation, brightness/dim and vibration settings.
SD remains authoritative when its settings file is available; when absent or
quarantined, these preferences can be restored without remounting. Settings
never previously copied to NVS cannot be reconstructed without their SD file.
The fallback excludes PIN, Vault, radio, screenshot and power/security policy.

## Hardware checks

1. Boot normally with no recovery entries; confirm Home/Lock, navigation,
   radios and SD work unchanged.
2. Confirm the prior waypoint crash fix. If it still panics, open Diagnostics
   after reboot and verify the relevant Maps operation is quarantined while
   unaffected tools remain accessible. Check the new Crash History evidence.
3. Use Retry this boot, test the suspect manually, and confirm stable only
   when it succeeds. If it panics again, confirm that the guard is restored.
4. Confirm ordinary restart/deep sleep preserve quarantine, but do not
   restart the previous screen. Verify clearing Crash History preserves GFR.
5. Check immediate Safe Mode after a pre-Home fault, then persistent Startup Recovery if Safe Mode itself fails. Verify a manual retry is explicit and only retries Safe Mode. Check Safe Mode behavior with simulator fault injection first, then a
   controlled hardware validation build. Do not deliberately create brownouts
   or force repeated faults on a watch with important unsaved data.

Limitations: a fatal CPU exception or watchdog reset cannot be safely caught
and returned to a tool menu. GFR is a post-reset containment mechanism, not
an RTOS process sandbox. Shared/unknown background faults without a reliable
owner use the system-level early-reset guard. Add-ons and legacy direct
entry points rely on the existing tool-policy admission checks; full
per-operation attribution requires an explicit checkpoint in each worker.

## Finding a trial tool

Retry this boot restores an eligible tool in its normal Tools folder. The confirmation also grants boot-local trials to any separately quarantined owning tool or required parent folder, without clearing unrelated quarantines. In Safe Mode, explicitly choose Exit Safe Mode & retry; merely requesting a retry cannot exit Safe Mode. If the owner is not already in the configured Shortcuts layout, it appears as a temporary shortcut for the remainder of the boot, including after Mark stable; the saved layout is unchanged. An individual feature trial uses the owning tool rather than a new standalone feature tile. Recovery Manager reports retry/save success or failure and also offers Open trial tool when available. Explicitly disabled or layout-hidden tools remain blocked and are explained in Recovery Manager. Mark each suspected entry stable only after successful testing, since the grants are otherwise revoked by a reset.

## Startup watchdog and Diagnostics access

Diagnostics opens a lightweight overview with Crash History and Recovery Manager. The existing detailed metrics and battery test live under Live System Reports; the first load formats one report per timer slice, and subsequent refreshes skip offscreen sections. Fine-grained report and boot substages are RTC breadcrumbs. Major startup checkpoints remain in NVS; first-loop jobs no longer make individual flash writes, and a failed current-marker write suppresses further attempts until startup completes or restarts. An incomplete startup marker on the immediately preceding panic/watchdog enters Safe Mode even if Home replaced the UI breadcrumb; interruption in Safe Mode escalates to the existing minimal rescue screen. Pre-first-frame evidence does not quarantine a stale tool identity. Recovery boot leaves the boot CPU clock/governor unchanged without overwriting the saved CPU preference. The new power/input substages distinguish USB/radio policy, saved CPU preference, activity restoration, PMU configuration and input callback installation.

The detailed report snapshot is copied directly into a reusable PSRAM buffer rather than the UI stack, with no internal-memory fallback; UI and storage reports refresh in separate slices. Crash History renders one startup entry and one crash report per page. A watchdog during recovery-policy flash access enters minimal rescue using retained evidence, without modifying the saved quarantine record. Rescue skips optional radio, storage and diagnostic-log initialization; retrying Safe Startup is explicit and may attempt to reopen the policy record. The early reset streak is cleared only after the startup observation window has completed, not simply because setup or the first loop has taken thirty seconds.
