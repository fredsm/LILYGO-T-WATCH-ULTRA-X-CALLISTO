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
Writer remains NFC-A NDEF, and Memory remains read-only Type 2 user area.
Diagnostics is local-only and shows live-on-refresh radio status and aggregate
reader result counters for this boot; no tag payloads or identifiers are logged.

Physical validation: compare A/B/F/V detection and NDEF on owned formatted
fixtures, check Classic identification without authentication, repeat Smart
Power pause/resume and Off cancellation, and test writer and memory separately.
Check folder/shortcut Back, disabled tools, existing Vault grants and Panel
capture rejection. The simulator tests discovery masks and result routing;
physical radio interoperability remains unverified.
