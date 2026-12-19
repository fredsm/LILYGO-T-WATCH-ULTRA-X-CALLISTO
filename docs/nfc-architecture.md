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

The interactive Reader waits for one tag until Stop or exit. Smart Power can
pause this wait, release the rail and resume discovery for the same request
on the visible, unlocked Reader screen. Automation and memory requests keep
their bounded deadlines. Writer waits up to 60 seconds from Write, checks
the deadline again before committing and stops after one attempt. A write
already sent to a tag is allowed to finish. Smart Power cancels a writer still
waiting for a tag. Wake never replays a write.

Saved Tags holds up to eight local NDEF profiles through secure_storage in NVS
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
Writer supports driver-detected writable NDEF on A/B/F/V (see D/F below); Memory remains read-only Type 2 user area.
Diagnostics is local-only and shows live-on-refresh radio status and aggregate
reader result counters for this boot; no tag payloads or identifiers are logged.

Physical validation: compare A/B/F/V detection and NDEF on owned formatted
fixtures, check Classic identification without authentication, repeat Smart
Power pause/resume and Off cancellation, and test writer and memory separately.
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
  access, area and previous message length. An identifier is not cryptographic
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
