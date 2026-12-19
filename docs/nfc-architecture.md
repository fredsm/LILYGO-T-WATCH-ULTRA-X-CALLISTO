# NFC manager and NDEF profiles

The NFC folder presents five shortcut-capable tools: NFC Reader, NFC Writer,
NFC Memory, Saved Tags and NFC Diagnostics. The previous MIFARE Audit and
Emulator catalog IDs stay reserved for stored layouts and Vault ACLs, but
are not launchable from the normal folder, shortcuts, recents or Panel.
MIFARE-specific experimental code is retained without a normal launch path;
Classic identification is integrated into Reader and does not try keys.
Writer and Memory have separate tool switches, with the legacy Reader switch
remaining an additional permission gate. Existing capture Vault grants still
use the Reader identity; no automatic grant migration or expansion. Existing reader
automations continue to use the shared `nfc_reader_manager.h` API, now also
available through `nfc_manager.h`. Hardware ownership is exclusive across reader,
writer, MIFARE and emulator.

The interactive Reader waits at most 15 seconds for Card Info and 30 seconds
for NDEF. Memory requests are capped at 10 seconds. Writer/Format has one
60-second lease from acquisition, including discovery and confirmation.
Smart Power cancels pending operations; wake never resumes an abandoned
manual read or write. An already-issued physical write may finish and
verify before release. See NFC-PM-A/B/C for current deadlines.

The legacy NVS backend holds up to eight local NDEF profiles through secure_storage
(with existing optional Vault encryption/grants) (24-byte name, 220-byte
content). Create or edit plain text and HTTP(S) URLs, or explicitly read a
supported complete NDEF record from a tag and review/save its content. No card
UID, memory dump, key or authentication record is retained. URLs are data, not
requests. The production Saved Tags screen does not offer emulation.

The deferred Emulator implementation has a built-in test text and saved-profile choices. Explicit Start
requests NFC-A listen/ISO-DEP, with a synthetic session-local NFCID. The
protocol exposes a read-only Type 4 NDEF application (CC and NDEF files);
arbitrary APDUs, writes and card identity replay are not supported. The
session ends after 60 seconds, on Stop, screen unload, display off, NFC power
off or tool disable. The manager releases session-owned power.

## Physical-watch limitation

The pinned [NFC-RFAL fork](https://github.com/lewisxhe/NFC-RFAL-fork/blob/7bde458/src/rfal_nfc.cpp#L114-L124)
rejects listen-mode discovery with `ST_ERR_NOTSUPP`. The pinned
[ST25R3916 driver](https://github.com/lewisxhe/ST25R3916-fork/blob/0c8e00f/src/rfal_rfst25r3916.cpp#L2426-L2469)
also explicitly stubs out the listen-mode functions. Consequently the current
watch cannot advertise a Type 4 tag using these dependencies. Start reports
the limitation and releases NFC ownership; it does not fall back to polling.
Saved Tags and existing reader/writer functions do not depend on listen mode.

The simulator defaults to the same unsupported behavior. Tests can explicitly
enable a mock ISO-DEP reader to exercise the protocol and lifecycle. A working,
compatible listen-mode RFAL driver and physical-reader interoperability testing
are prerequisites before physical emulation can be called supported.

## Card-aware discovery and diagnostics

Reader Card Info and NDEF request NFC-A/B/F/V polling, with 212 kb/s NFC-F.
Card identity displays the detected technology and advisory family; SAK is
not proof of a particular chip. NDEF support depends on RFAL detection and
formatting; Classic protected memory is not treated as writable NDEF.
Writer supports driver-detected writable NDEF on A/B/F/V (see D/F below); Memory supports read-only Type 2 and bounded standard Type 5 blocks (see G/I).
Diagnostics is local-only and shows live-on-refresh radio status and aggregate
reader result counters for this boot; no tag payloads or identifiers are logged.

Physical validation: compare A/B/F/V detection and NDEF on owned formatted
fixtures, check Classic identification without authentication, repeat Smart
Power cancellation and explicit restart, and Off cancellation, and test writer and memory separately.
Check folder/shortcut Back, disabled tools, existing Vault grants and Panel
capture rejection. The simulator tests discovery masks and result routing;
physical radio interoperability remains unverified.

## NFC-A to NFC-O resource acceptance gate

Baseline: 8b10893 (NFC tool reorganization). The plan is conditional on no
idle resource regression. Do not add an NFC worker, background scan, periodic
diagnostic timer, always-on controller, boot-time profile scan, or resident
data cache. Preserve Auto/On/Off, Smart Power and the UI task's SPI/PMU
ownership. Compare real hardware current, light-sleep counters, idle NFC
allocation and UI stack headroom against this baseline before accepting the
remaining phases. Flash code will grow with features; idle RAM and radio duty
cycle must not grow merely because a feature is installed. Active operations
must have a bounded budget, release it on exit, and reject work on pressure.

### NFC-A/B/C foundation

- Reader and Writer share one owner-checked RFAL discovery helper. Card Info
  remains a cheap identification-only operation; no extra capacity-probe
  transaction is added. NDEF Read reports the area length and access state
  from the detection already required by RFAL. Chip family labels remain
  advisory, not proofs of identity or authentication.
- Driver assessment (installed pinned RFAL source): poll A/B/F/V; NDEF
  dispatch for Type 2/3/4/5; no supported Type 1 NDEF dispatch or physical
  listen mode. Writer remains NFC-A and memory remains Type 2. Actual
  interoperability and access rights depend on the card and hardware.
- One complete NDEF message, up to 512 bytes and 32 non-chunked records.
  The pure codec walks borrowed views with no heap, recursion or record pool;
  it validates the complete message before calling the visitor. Oversized,
  truncated, inconsistent, chunked or malformed messages fail closed.
  Generic caller-buffer encoding is available for the later Writer stage.
  Read displays UTF-8 Text and URI data; MIME/external/unknown records are
  reported as metadata only. No execution or automatic persistence.
- No additional request allocation: NDEF uses the existing Type 2 memory
  buffer as temporary scratch, wipes it before completion, and does not
  publish it as a memory snapshot. The result occupies at most 2056 bytes,
  as before; record count uses prior alignment padding. Saved Tags remains
  a single-record profile store and rejects multi-record imports explicitly.
- No expanded writing, automatic formatting, credentials, persistent card
  library, Panel endpoints, or low-power controller experiment in this batch.

Phase acceptance: native codec fixtures test short/long records, multi-record
flags, truncation, lengths/count bounds and valid URI prefixes. Simulator
reader fixtures verify successful read, rejection, scratch clearing,
ownership release and NFC PSRAM baseline restoration. On watch, check A/B/F/V
discovery on owned tags, NDEF access reporting for empty/read-only/writable
tags and repeated read/cancel cycles; no idle scan or NFC rail regression.


### NFC-D/E/F: Reader, verified Writer and explicit initialization

- Reader displays advisory family, technology, UID, record count, NDEF
  area, access and message length, and specific read errors. Card Info
  explicitly does not probe NDEF. Text and common URI types are displayed
  without executing content or exposing unsupported binary payloads.
- Writer constructs one bounded NDEF record using the shared codec: Text,
  URL/custom URI, Phone, Email, SMS or Location URI. The field snapshot is
  the encoded message, not a truncated UTF-8 string. Discovery uses A/B/F/V;
  the pinned RFAL driver must detect writable or initialized NDEF and
  approve the encoded message size, including technology-specific overhead.
  Classic, unknown access and unformatted targets are rejected.
- Replacement requires explicit confirmation; the field is off while waiting,
  then discovery reselects and checks the same tag identifier, technology,
  access, area, previous message length and exact previous message bytes.
    Replacement refuses existing messages above 512 bytes or if temporary
    PSRAM allocation/read fails. An identifier is not cryptographic
  authentication. All operations share the original 60-second deadline.
  Writes are attempted once, and a freshly initialized NDEF context reads
  back the raw bytes for exact verification. Failed or uncertain writes are
  never silently retried. No automatic formatting.
- Format is separately invoked and limited to NFC-A Type 2 tags with an
  existing valid v1.0 capability container, free access, zero static lock
  bytes and entirely zero-filled advertised user area (16–1008 bytes).
  Checks are cooperative (four reads per scheduler pass), repeated after
  explicit confirmation and reselection. Initialize only empty NDEF and
  re-detect it. No virgin CC guessing, protected tags, destructive erase,
  configuration pages, or general formatting of other technologies.
- No additional task/timer, polling at idle or resident message buffer.
  One transient PSRAM-only session (at most 1200 bytes) contains encoded
  message, read-back scratch and target metadata, wiped/released on every
  exit. In Auto, the normal exclusive NFC lease is released immediately
  after failure, success, timeout, cancellation, screen exit or Smart Power.
  On hardware, verify resource and power acceptance against A–C and baseline.

Device checklist: owned writable/empty/read-only/undersized Type 2 and
available Type 3/4/5 fixtures; remove/change the tag at confirmation,
interrupt by Back/Off/screen off/Smart Power, check one verified write and
failed verification without retry; initialize an eligible blank CC-backed
tag and verify that nonempty/protected/unknown tags are rejected. Check
NFC memory baseline and RF field behavior before and after each operation.

### NFC-G/H/I: Memory inspector and SD library

- Physical memory requests are separate from NDEF reads. The existing Type 2
  path inspects the CC, reads user pages only and reports advertised access;
  standard addressed NFC-V Get System Information supplies the block count and
  block size for Type 5. Only complete captures up to 1008 bytes are accepted.
  Unknown geometry, extended-address requirements, malformed responses,
  protected/unreadable blocks and oversized cards fail closed; no partial
  result or authentication attempts. Type 3/4 use NDEF or Card Info rather
  than arbitrary physical files, and Classic sectors remain unsupported.
  All read work is bounded to four transactions per scheduler pass. The
  existing 2056-byte request allocation is unchanged (summary reduced by
  two bytes for memory geometry). No new radio owner or scanning service.
- The memory tool renders eight pages/blocks at a time, toggles hex/ASCII,
  and compares only captures with matching technology, identifier, start,
  size and geometry. A UID is advisory, not authorization. RAM slots are
  wiped on screen exit, lock, policy or media change. Named snapshots use
  /nfc/snapshots/before and /nfc/snapshots/after, with a bounded CNS1
  geometry/UID/data record and corruption checksum; Vault provides actual
  authentication when configured. Choose BEFORE/AFTER, then Named snapshots
  to save, list or load a named capture. Named saves never overwrite.
  A matching pair can export a named difference report in /nfc/exports;
  incompatible capture protection policies refuse report export. Fixed legacy
  before/after text files stay compatible, with bounded saved-file preview.
- Saved Tags now uses /nfc/profiles/<group>/<name>.nfc, versioned
  CALLISTO-NFC1 Text or supported URI records; group/name inputs are ASCII
  FAT-safe (up to 24 bytes). Eight names per page, group browser, optional name filter, no
  whole-card index or persistent profile cache. Create, edit, rename/move and
  confirmed delete act on one file; rename copies first and never removes the
  source until the copy succeeds. Read NDEF and review, or prefill Writer
  without automatically energizing or committing. Explicit standard raw
  single-record NDEF import reads /nfc/imports/<name>.ndef; export creates
  /nfc/exports/<name>.ndef without overwrite. Under a protected profile policy
  exports remain encrypted TENC containers rather than plaintext NDEF files.
  Unsupported binary, multi-record, arbitrary custom schemes and credentials
  are not imported. No UID included in profiles.
- Explicit Copy legacy NVS profiles migrates into Legacy group, preserves
  old slots, uses deterministic fallback names for invalid FAT names, verifies
  read-back, and refuses conflicting content. It can be repeated after an
  interruption; no auto-migration or erase. The legacy API and reserved
  Emulator remain compatible. Existing profile/before/after Vault grants,
  sealed policies and atomic storage replacement are reused; names remain visible as filesystem metadata. New protected
  files require the configured key. Protection cannot be changed after
  named data exists; configure before creating the library. Parent folders
  are repaired idempotently, never recursively scanned at boot. Panel's
  existing /nfc path exclusion protects the entire tree.
- Use SD-backed profiles when SD is available, no silent fallback writes to NVS.
  No new task or timer: existing Saved Tags UI timer pauses while hidden.
  Transient storage and crypto operations happen only on explicit actions;
  snapshot/report encode buffers are PSRAM-only and wiped/released. A report
  may temporarily allocate 8 KiB PSRAM in addition to two active captures.
  Hardware current, responsiveness and stack high-water remain acceptance
  measurements, not inferred from simulator checks.

Physical checks: standard small ISO15693 and Type 2 tags including removed,
read-only, unsupported and oversized fixtures; compare distinct tags and
same owned tag across captures; save/reload after screen exit; SD eject/USB,
Vault lock/deny, interrupted named write, protected migration, duplicate
names and export policy. Confirm no idle NFC rail or retained snapshot/profile
payload, and compare power/sleep counters with baseline.

### NFC-J/K/L: explicit handoffs, interchange and health

- Reader offers Save tag and Write content only after a complete, supported
  single-record Text/URI result fits the 220-byte profile limit. These
  actions open the destination editor with the content for review; they
  do not save automatically, energize NFC or write to a card. Writer
  re-encodes the content (Text uses the selected language, default en),
  not the original raw NDEF message, identity or memory. The Reader's
  Memory shortcut starts a separate explicit physical-memory capture;
  raw bytes never become a Saved Tags profile. Back from the snapshot
  archive closes the archive first.
- The Reader draft is one PSRAM-only NfcProfile, allocated only after a
  transferable read and wiped on a new read, screen unload, lock/off,
  policy or media/Vault epoch change. The existing request budget is
  unchanged. Reader-origin and Saved-origin Writer navigation are distinct;
  returning from Writer or Saved Tags does not preserve the previous tag
  payload. Unloading Writer clears its value; screen lock/off cancels an
  outstanding write and clears its editor. Foreground Reader waits are now bounded and cancelled by Smart Power
  (see NFC-PM-A/B/C).
- Saved Tags imports named plaintext single-record .ndef or versioned
  CALLISTO-NFC1 .nfc files from /nfc/imports. Export creates the equivalent
  single-profile .ndef or .nfc in /nfc/exports without overwriting; restore
  reads that folder via the same dataset-specific Vault grant and policy.
  Review and explicitly Save to the chosen group. Native backup is content
  plus kind, with its name derived from the filename (not a whole-group
  archive). Protected exports remain authenticated TWENC containers even
  with the .ndef/.nfc extension; restore needs the original configured
  key and grant. Raw external import never decrypts a container. Reject
  unsupported formats, invalid names, malformed payloads and oversized
  inputs. A sealed profile policy cannot be downgraded; configuring a
  different key after existing profile exports also refuses rather than
  stranding them. NVS migration remains explicit and non-destructive.
- Diagnostics Refresh observes the last real controller initialization
  attempt, counters for initialization/discovery failures, Reader
  detections per technology, Smart Power cancellations, read/write/format
  outcomes, last and maximum elapsed session time (including tag wait,
  pauses and confirmation), tracked current/peak NFC PSRAM, allocation
  failures and dataset protection status. If initialization fails, release
  the rail and owner; no separate diagnostic probe or retry loop.
  Health means the last observed initialization result, not an RF range
  or antenna self-test. Counters are boot-local scalar data only (at most
  160 bytes for the new statistics structure); no identifiers, payloads,
  logs, timers, workers, or background SD accesses are added.

Acceptance: read a supported owned tag, transfer to each editor, cancel
without changing tag or SD, save deliberately, review a profile and write
only after explicit confirmation; reject multi-record/unsupported transfers.
Check navigation from Reader, folder and shortcuts, including Back from a
named snapshot dialog. Verify that card replacement, media removal, PIN
lock and Vault epoch changes clear drafts and that Smart Power does not
replay writes. Export and restore plain/protected profiles, tamper with
a protected backup, revoke the grant or lock the Vault, test duplicate
names and no plaintext downgrade. Refresh diagnostics while NFC is Off,
Auto idle and after read/write/format failures; verify no additional
controller initialization or RF field activation from the refresh.
Measure real current and UI stack high-water on the watch.

### NFC-M: secure Panel Saved Tags management

- Panel > Tools > Saved Tags exposes only ordinary NDEF Text/URI profiles.
  Browse paged groups, filter/list, review/create/edit/delete profiles,
  import a bounded plaintext .ndef/.nfc from the browser or SD, and
  export/restore individual backups on the watch SD. Imports are previews
  until an explicit save; duplicate names require deliberate replacement
  in the editor. Browser input is bounded to 512 bytes and the existing
  220-byte profile payload limit.
- Requires a Manage session, enabled Saved Tags, awake unlocked watch,
  fully unlocked Vault, and explicit physical watch PIN approval. The
  approval is scoped to profiles for at most 120 seconds and is invalidated
  by lock/off, Vault epoch, media change, Panel pause/end or End access.
  Protected profiles additionally require the configured key's exact
  Panel grant and the normal Saved Tags policy. Browser contents are
  cleared on navigation, pause, logout or local approval expiry; content
  already revealed to a browser cannot be recalled.
- Existing sensitive Panel SD job queue and storage policy are reused;
  no new worker, watch timer, persistent catalog, RF claim or remote tag
  operation. Generic /nfc file access and NFC screen sharing remain
  forbidden. Exports stay on the watch SD; protected exports retain the
  authenticated container, without plaintext downgrade. Raw tag memory,
  UID, keys and emulation do not enter Panel.

### NFC-N: interrupt wake feasibility (not enabled)

The bundled ST25R3916 RFAL implements rfalWakeUpModeStart,
rfalWakeUpModeHasWoke and rfalWakeUpModeStop. Its wake-mode worker
(rfalRunWakeUpModeWorker, called from rfalWorker) consumes measurement
IRQs and updates RFAL wake state. The board has NFC_INT (GPIO5), but
CALLISTO currently treats powered NFC as a light-sleep blocker.
IRQ availability alone does not prove a reliable ESP32-S3 wake source
or lower total current. Do not arm wake mode, keep the rail on, poll
RFAL at idle or change Smart Power admission in this release.
Diagnostics marks tag wake deferred.

Future experiment: measure controller/rail current with and without
representative tags; validate IRQ polarity, wake-source support, false
triggers, recovery/deactivation and SPI ownership; compare total current
and sleep duration against NFC Auto idle. Only enable if measured
results justify it and OFF still forbids the rail. Emulation remains
a separate driver/hardware project.

### NFC-O: release freeze and acceptance

Regression targets: NFC NDEF/snapshot validation, reader manager,
emulator gating, selective secure storage, Panel API and embedded
Panel JavaScript, original UI interaction and radio/power tests.
Added authorization, explicit revocation, interchange, duplicate
rejection, generic SD exclusion, Vault lock and ViewOnly denial tests;
protected storage tests exact Panel grant admission and revocation.
Discard both stale snapshots before replacing capture buffers after an
epoch/media change, rather than reviving a prior capture.

Physical acceptance (not established by simulator or compilation):
- NFC Off blocks all physical operations; Auto has no powered idle
  field and returns to idle after completion, cancellation or timeout.
- Owned A/B/F/V discovery; supported Text/URI read/write/verify and
  blank Type 2 formatting; Type 2/5 memory capture; unsupported,
  removed, read-only and oversized cases; verify with another reader.
- Repeated entry/exit, PIN lock, sleep, SD eject/USB and Vault grant
  changes; compare NFC PSRAM baseline and stack high-water; no replay
  of writes or retained capture/draft.
- Panel Manage approval, unlocked Vault, denied/revoked key grant,
  expiry, media removal, ViewOnly, import/export/restore and duplicate
  handling, protected ciphertext and generic path/screen blocking.
- Measure current and sleep counters with NFC idle, active, cancelled
  and forced On; no new idle polling from M-O.

Feature freeze after consolidated firmware and simulator CI; physical
acceptance remains a separate checklist. Tag wake integration and
emulation are explicitly outside the freeze, not working features.


### NFC-PM-A/B/C: bounded manual operations and manager profiles

- Manual Card Info 15 s, NDEF 30 s, memory 10 s, write/format 60 s.
  Existing one-shot callers default to 10 s, with 1 s minimum and
  mode-specific maximum. All timing uses unsigned elapsed time. The
  manager grants one immutable Normal lease per owner; raw Reader
  leases are capped at 30 s, Writer and reserved owners at 60 s.
  Another acquire cannot renew or replace an active lease.
- One manager deadline plus prior result-retention expiry feed the
  existing cooperative scheduler and wake planner. No new worker, timer,
  idle polling, payload or RF field is introduced. Revoke at the first
  safe UI/SPI service opportunity; in-flight synchronous driver calls
  and reserved worker cancellation must finish safely, not cut the rail
  mid-transaction. No new discovery or mutation after the deadline.
  Writer still verifies an already-issued write; reserved MIFARE remains
  hidden and must cooperatively acknowledge stop before release.
- Smart Power revokes pending manual leases rather than pausing/resuming.
  Auto returns to Off; ON returns to Standby outside Smart Power;
  OFF continues blocking every consumer. No automatic restoration of a
  completed manual operation. Existing reserved emulator follows the
  same manager deadline, without enabling its unsupported hardware mode.
- NfcPowerProfile exposes Off, Standby, Normal and LowPowerDetect.
  Off/Standby are observed states, Normal an operational lease, and
  LowPowerDetect is reserved and rejected without powering the radio.
  Normal represents the exclusive operation (including confirmation
  while the RF field is off), not a measured RF power level. No separate
  Performance profile. Diagnostics shows actual profile, remaining lease
  time and Smart Power cancellations.
- PM-D onward: hardware detection, IRQ servicing, subscriptions,
  rearming and power measurements. No Automation engine, rule, worker,
  SDK grant expansion or new sleep blocker added in A-C.

Regression: exact expiry, late tag, repeated acquire not renewing a
lease, duration clamp, Auto/ON return state, low-power rejection without
initialization, SPI contention deferring safe cleanup, Smart Power
cancellation and no replay on wake. Repeat on real hardware and measure
rail behavior, current and UI headroom before enabling low-power detect.


### NFC-PM-D/I: experimental interrupt detection and future consumer interface

The manager now implements a scoped, opt-in (maximum 60 s) detection
subscription. No Automation engine, persistent enable setting, direct
SDK grant or background worker is introduced. Production raw Normal
lease admission remains unchanged. LowPowerDetect is accessible only
through an explicitly experimental subscription on an awake unlocked
watch. NFC Diagnostics offers a 60s trial; start with no card, refresh
to view counters and acknowledge the result without exposing a UID or
payload. Stop or leave Diagnostics to cancel. The trial is not enabled
at boot and never silently falls back to software polling.

PM-D hardware adapter: ST25R3916 RFAL wake-up mode with hardware amplitude
measurement, 500 ms internal interval, delta 4, automatic initial
reference, software detection and periodic timeout IRQ disabled. These
are provisional experimental parameters, not calibrated specifications.
Existing driver IRQ handler only marks pending; manager checks the
asserted NFC_INT GPIO level in existing scheduler admission and services
the RFAL wake mode on the UI task only when asserted and SPI is available.
Stop wake mode before Normal discovery; driver start/stop error resets
the rail rather than leaving an unknown active state.

PM-E/G interface: one scoped subscription ID; CardInfo or NDEF request,
state, take once, acknowledge without copying, cancel/revoke. IRQ
escalates into the existing bounded read mailbox (at most 10 s and never
beyond remaining subscription life). Normal result holds no RF claim.
User manual operations preempt the detector; no automatic write. One
consumer and bounded trial lifetime are intentional admission constraints
until hardware acceptance; a future Automation engine can multiplex
its rules and request a subscription through the UI-task manager.

PM-F: Smart Power, blank/locked screen and motion glance suspend detection
and release its rail/result. An explicit normal activity may rearm an
unexpired subscription; unrelated timer wakes do not. User OFF, disabled
tool, USB handover and shutdown revoke it. Expiry includes suspended
time. No change to powered-NFC light-sleep blocker or wake-source GPIO
configuration: sleep-capable detection is NOT enabled or validated.

PM-H: one delivered result at a time, duplicate identity suppressed
until a no-tag timeout or suspension; this is best-effort presence
deduplication, not authentication or proof of removal. Re-arm after
2 s, duplicate cooldown 4 s, faults back off 4/8 s and terminate at
three consecutive failures. Driver failure or no tag does not initiate
a continuous polling loop. No retained payload after cancellation.
Use existing wake deadline and scheduler; no new periodic timer.

PM-I acceptance: in simulator exercise no-IRQ idle, SPI contention,
IRQ to Normal then result, one-shot take, duplicate suppression,
manual preemption, suspension/rearm only after activity, bounded
trial expiry, fault backoff, failure shutdown and Auto/ON release state.
On watch, verify both RFAL start/stop and independent IRQ handling,
false detections with hand/wrist motion, reference calibration with tag
absent, repeated approach/removal, A/B/F/V fixtures, shared SPI SD
traffic, radio OFF and watch lock. Compare total current and sleep
counters against Auto idle and ordinary polling; do not label controller
measurements as watch battery measurements. Enable broader or longer
subscriptions only after those physical acceptance tests.

Reliability review: stops during shared SPI/PMU contention block new claims
immediately and defer hardware teardown until admission. A genuine wake
during deferred detector teardown is remembered without extending the trial.
Foreground memory captures cancel and clear on PIN lock. Disabling Diagnostics
cancels its own trial. Panel NFC approvals and outstanding results also
expire on Vault grant edits, without an additional UI-task SD query.
