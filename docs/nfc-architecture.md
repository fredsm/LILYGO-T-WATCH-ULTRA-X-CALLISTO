# NFC manager and NDEF profiles

The NFC folder contains four independently enabled and shortcut-capable tools:
Reader / Writer, MIFARE Audit, Emulator and Saved Cards. Existing reader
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

Saved Cards holds up to eight local NDEF profiles in NVS (24-byte name, 220-byte
content). Create or edit plain text and HTTP(S) URLs, or explicitly read a
supported complete NDEF record from a tag and review/save its content. No card
UID, memory dump, key or authentication record is retained. URLs are data, not
requests. A profile can be opened in Emulator without transmitting.

Emulator has a built-in test text and saved-profile choices. Explicit Start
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
Saved Cards and existing reader/writer functions do not depend on listen mode.

The simulator defaults to the same unsupported behavior. Tests can explicitly
enable a mock ISO-DEP reader to exercise the protocol and lifecycle. A working,
compatible listen-mode RFAL driver and physical-reader interoperability testing
are prerequisites before physical emulation can be called supported.
