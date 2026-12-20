# Internal Vault and IDWallet storage

The existing 9.375 MiB FFat partition is shared with settings and API profiles.
Firmware does not repartition or automatically format internal flash.

## Authoritative local storage
The one-time legacy SD-primary upgrade has been retired. This firmware assumes
existing records have already been transferred by the previous firmware.
Fresh setups create their records directly in FFat without an SD card.
Existing initialization markers and mirror ownership IDs remain intact.

Internal flash is authoritative. Normal Vault access (including permitted
credentials) and Wallet record CRUD do not need the SD. Secure file imports,
explicit exports, Catima imports and portable backups still need their source
or destination SD. The same Vault encryption and passphrase/key wrappers are
used; IDWallet retains its existing PIN-gated UI and unencrypted card format.

The SD worker reconciles the authoritative manifest after changes, boot and SD
remount, or when Sync to SD is requested. Copies are staged and read back before
publication; index files are copied last, then obsolete managed records removed.
No plaintext Vault records are copied. A per-store owner identifier protects
unrelated existing SD data; a blank replacement card is automatically populated.
Do not delete the mirror-owner file. An interrupted or failed sync is retried.
Sync is eventually consistent, not an atomic cross-device transaction. While
a large file is being copied, another flash operation may return busy and can
be retried. USB ownership pauses synchronization, not primary storage access.

The SD mirror uses the current device-bound encrypted Vault index. Keep using
Vault's existing portable encrypted backup operation for recovery following NVS
loss or on another watch. The NVS anchor and device key are never exported.
There is no automatic SD-to-flash fallback to prevent stale
records or permissions from being restored inadvertently. For Wallet retain
the SD mirror and original Catima export for disaster recovery.

If internal flash cannot mount with initialized records, Layout Manager will refuse to
format it. A full firmware erase may destroy both internal records and NVS;
use a non-erasing firmware update and export portable backups first.

## NVS-A-G: bounded tool configuration migration

NVS remains 20 KiB; the existing 9.375 MiB FFat partition is not reformatted
or resized. `Diagnostics > NVS Usage` is a read-only, paged inventory of
namespace payload sizes and key counts plus actual NVS entry counts. It never
reads or displays values or lists individual credential keys. Payload bytes exclude
NVS metadata, page overhead and garbage collection requirements.

The exact `FlashPreferences` allowlist migrates Maps active settings, scope,
file rules, collection overrides, four profiles, both online providers, routing
and search providers; External GPS provider; eight legacy NFC slot payloads
(plain or existing authenticated ciphertext); BLE signature rules and alert
history; and detailed crash ring slots. File payloads preserve existing schemas
and decoder/permission checks. Nonsecret records and already protected payloads
use the shared nonblocking InternalFlashLease, with per-key size bounds, PSRAM
scratch, alternating committed slots, verified staged writes, checksums and a
persistent initialization marker. No SD handle is needed. Missing or damaged
committed records fail closed rather than silently restoring stale NVS values.
Deletion publishes a durable tombstone and replaces the prior live payload;
this is logical deletion, not physical flash secure erase. The NFC Vault
policies, grant checks, existing encrypted format and plaintext/cipher selection
are unchanged. Grouped NFC profiles and snapshots remain on SD.

Legacy migration copies and compares the existing bytes before publication.
NVS is read-only during the first migration. Subsequent boots validate the
committed record, reclaiming only a legacy key whose recorded original length
and checksum still match. An actual user deletion may remove that exact legacy
key after publishing the tombstone. If older firmware changes the legacy value,
it is retained rather than guessed or erased. Unavailable/corrupt storage does
not permit creating replacement defaults. After stable startup and while the
watch is awake, unlocked, idle and outside Safe Mode, one allowlisted ordinary
settings key is inspected per maintenance slice; unused legacy settings can
therefore be reclaimed without opening every tool. NFC migrations occur via its
own profile API. Crash capture still writes RTC/NVS before normal startup;
a separate bounded archive service copies details after settling and keeps the
NVS sequence anchor. Startup trace, fault-recovery decisions, PIN, Vault device
key/anchor, radio modes, network permission and tool policy remain in NVS.
The small diagnostic error journal remains in NVS to avoid making early-startup
logging depend on FFat. GPS location checkpoint now writes a 56-byte versioned
record instead of the 488-byte legacy representation; older records remain
readable. Receiver-backup historical key identifiers use a sparse binary
representation (8 + 16 bytes per retained ID), preserving all old key IDs and
fail-closed deletion protection. Old format is readable; compaction occurs on
the next eligible database-key registration. Existing GPS Internet Assistance
legacy NVS keys are reclaimed only if an exact normalized config and quota
match a verified slot on a later boot; ambiguous legacy values are retained.

Use non-erasing upgrades. An explicit full FFat or NVS erase is outside the
migration guarantee. After verified migration/cleanup, downgrading to firmware
that does not read these records cannot restore current settings from NVS.
Do not downgrade without compatible backups. No partition change, broad NVS
clear or automatic format is performed. Severe FAT power-loss damage beyond
recoverable staged/committed files requires recovery from backup.
